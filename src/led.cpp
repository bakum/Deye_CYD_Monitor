/**
 * RGB-светодиод на задней стороне CYD (обе прошивки): зелёный / красный / мигающий красный.
 * Логика инвертирована (LOW = горит), поэтому в PWM пишется 255 - яркость.
 * Мигание идёт от Ticker (задача esp_timer): работает и пока setup() ждёт Wi‑Fi, loop() не блокирует.
 */
#include <Arduino.h>
#include <Ticker.h>
#include "config.h"
#include "led.h"
#include "inverter.h"

// Канал LEDC 0 занят подсветкой дисплея (display.cpp)
static const uint8_t LED_CH_RED = 1;
static const uint8_t LED_CH_GREEN = 2;
static const uint32_t LED_BLINK_HALF_MS = 500;

static Ticker blinkTicker;
static volatile LedMode ledMode = LED_RED_BLINK;
static volatile bool blinkLit = true;  // фаза мигания: горит

static void ledWrite(uint8_t red, uint8_t green) {
    ledcWrite(LED_CH_RED, 255 - red);
    ledcWrite(LED_CH_GREEN, 255 - green);
}

/** Выставить цвет по текущему режиму и фазе мигания. */
static void ledApply() {
    switch (ledMode) {
        case LED_GREEN:     ledWrite(0, LED_LEVEL); break;
        case LED_RED:       ledWrite(LED_LEVEL, 0); break;
        case LED_RED_BLINK: ledWrite(blinkLit ? LED_LEVEL : 0, 0); break;
        default:            ledWrite(0, 0); break;
    }
}

static void blinkTick() {
    if (ledMode != LED_RED_BLINK) return;
    blinkLit = !blinkLit;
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
    blinkLit = true;
    ledApply();
    blinkTicker.attach_ms(LED_BLINK_HALF_MS, blinkTick);
}

void ledSetMode(LedMode mode) {
    if (mode == ledMode) return;
    ledMode = mode;
    blinkLit = true;
    ledApply();
}

LedMode ledGetMode() { return ledMode; }

static const uint32_t LED_STALE_MS = 60000;  // как «INV!» в статус-баре: ответа нет дольше минуты

void ledUpdate() {
    uint32_t lastOk = inverterGetLastSuccessTimestamp();
    float v = inverterGetGridVolts();
    int p = abs((int)inverterGetGridPower());  // экспорт в сеть — тоже сеть подключена
    LedMode mode;
    if (lastOk == 0 || millis() - lastOk > LED_STALE_MS) {
        mode = LED_RED_BLINK;
    } else if (v < GRID_OFF_VOLTS) {
        mode = LED_RED;
    } else if (v > GRID_HIGH_VOLTS && p < GRID_IDLE_WATTS) {
        mode = LED_RED;  // перенапряжение: инвертор отключился от сети и из неё не берёт
    } else {
        mode = LED_GREEN;
    }
    if (mode == ledMode) return;
    ledSetMode(mode);
    Serial.printf("[%lu] LED: %s (%.1fV, %dW)\n", (unsigned long)millis(),
                  mode == LED_GREEN ? "green" : mode == LED_RED ? "red" : "blink", v, p);
}
