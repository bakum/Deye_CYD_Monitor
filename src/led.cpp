/**
 * RGB-светодиод на задней стороне CYD (обе прошивки): зелёный / жёлтый / красный / мигающий красный /
 * красный «пульс» и частое мигание (низкий заряд без света).
 * Логика инвертирована (LOW = горит), поэтому в PWM пишется 255 - яркость.
 * Мигание идёт от Ticker (задача esp_timer): работает и пока setup() ждёт Wi‑Fi, loop() не блокирует.
 */
#include <Arduino.h>
#include <Ticker.h>
#include "config.h"
#include "led.h"
#include "inverter.h"
#include "batt_low.h"

// Канал LEDC 0 занят подсветкой дисплея (display.cpp)
static const uint8_t LED_CH_RED = 1;
static const uint8_t LED_CH_GREEN = 2;
// Ticker тикает раз в 125 мс, рисунки мигания считаются в тиках:
// RED_BLINK — 4 тика горит / 4 нет (0,5 с), RED_PULSE — гаснет на 1 тик из 8 (раз в секунду),
// RED_FAST — меняется каждый тик (4 раза в секунду).
static const uint32_t LED_TICK_MS = 125;

static Ticker blinkTicker;
static volatile LedMode ledMode = LED_RED_BLINK;
static volatile uint8_t tickCount = 0;  // тики с начала текущего режима

static void ledWrite(uint8_t red, uint8_t green) {
    ledcWrite(LED_CH_RED, 255 - red);
    ledcWrite(LED_CH_GREEN, 255 - green);
}

/** Выставить цвет по текущему режиму и фазе мигания. */
static void ledApply() {
    uint8_t t = tickCount;
    switch (ledMode) {
        case LED_GREEN:     ledWrite(0, LED_LEVEL); break;
        case LED_YELLOW:    ledWrite(LED_LEVEL, LED_YELLOW_GREEN); break;  // красный + немного зелёного
        case LED_RED:       ledWrite(LED_LEVEL, 0); break;
        case LED_RED_BLINK: ledWrite((t / 4) % 2 == 0 ? LED_LEVEL : 0, 0); break;
        case LED_RED_PULSE: ledWrite(t % 8 != 7 ? LED_LEVEL : 0, 0); break;
        case LED_RED_FAST:  ledWrite(t % 2 == 0 ? LED_LEVEL : 0, 0); break;
        default:            ledWrite(0, 0); break;
    }
}

static void blinkTick() {
    LedMode m = ledMode;
    if (m != LED_RED_BLINK && m != LED_RED_PULSE && m != LED_RED_FAST) return;
    tickCount = tickCount + 1;
    ledApply();
}

void ledInit() {
    pinMode(CYD_LED_BLUE, OUTPUT);
    digitalWrite(CYD_LED_BLUE, HIGH);  // синий не используется — выключен
    ledcSetup(LED_CH_RED, 5000, 8);
    ledcSetup(LED_CH_GREEN, 5000, 8);
    ledcAttachPin(CYD_LED_RED, LED_CH_RED);
    ledcAttachPin(CYD_LED_GREEN, LED_CH_GREEN);
    ledMode = LED_RED_BLINK;
    tickCount = 0;
    ledApply();
    blinkTicker.attach_ms(LED_TICK_MS, blinkTick);
}

void ledSetMode(LedMode mode) {
    if (mode == ledMode) return;
    ledMode = mode;
    tickCount = 0;  // новый рисунок начинается с «горит»
    ledApply();
}

LedMode ledGetMode() { return ledMode; }

// Ответа нет дольше 90 с. Во сне опрос раз в 30 с: один потерянный ответ (промежуток ~60 с)
// ещё не считается потерей связи.
static const uint32_t LED_STALE_MS = 90000;

// Дом питается от батареи: разряд выше BATT_DRAIN_ON_W держится BATT_DRAIN_HOLD_MS (короткие
// всплески при скачке нагрузки не считаются). Снимается, когда разряд упал ниже BATT_DRAIN_OFF_W.
static uint32_t drainSince = 0;   // с какого момента разряд выше порога, 0 — нет
static bool battDrain = false;

static void battDrainCheck(int battPower) {
    if (battPower > BATT_DRAIN_ON_W) {
        if (drainSince == 0) drainSince = millis();
        if (millis() - drainSince >= BATT_DRAIN_HOLD_MS) battDrain = true;
    } else {
        drainSince = 0;
        if (battPower < BATT_DRAIN_OFF_W) battDrain = false;
    }
}

void ledUpdate() {
    uint32_t lastOk = inverterGetLastSuccessTimestamp();
    float v = inverterGetGridVolts();
    int p = abs((int)inverterGetGridPower());  // экспорт в сеть — тоже сеть подключена
    int bp = inverterGetBattPower();            // signed: > 0 — разряд
    battDrainCheck(bp);
    LedMode mode;
    if (lastOk == 0 || millis() - lastOk > LED_STALE_MS) {
        mode = LED_RED_BLINK;
    } else if (battLowGetLevel() == 2) {
        mode = LED_RED_FAST;   // света нет, заряд ≤ BATT_LOW_CRIT_SOC
    } else if (battLowGetLevel() == 1) {
        mode = LED_RED_PULSE;  // света нет, заряд ≤ BATT_LOW_WARN_SOC
    } else if (v < GRID_OFF_VOLTS) {
        mode = LED_RED;
    } else if (battDrain) {
        mode = LED_YELLOW;  // свет есть, но дом питается от батареи (в том числе при перенапряжении)
    } else if (v > GRID_HIGH_VOLTS && p < GRID_IDLE_WATTS) {
        mode = LED_RED;  // перенапряжение без разряда батареи (днём от солнца): инвертор не берёт из сети
    } else {
        mode = LED_GREEN;
    }
    if (mode == ledMode) return;
    ledSetMode(mode);
    static const char* const names[] = {"off", "green", "yellow", "red", "blink", "pulse", "fast"};
    Serial.printf("[%lu] LED: %s (%.1fV, grid %dW, batt %dW, SOC %u%%)\n", (unsigned long)millis(),
                  names[mode], v, p, bp, inverterGetBattSOC());
}
