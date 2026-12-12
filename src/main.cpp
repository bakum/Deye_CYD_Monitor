/**
 * Deye CYD Monitor — точка входа.
 * Инициализация модулей и главный цикл (BOOT-кнопка, таймаут экрана, опрос инвертора).
 */
#include <Arduino.h>
#include "config.h"
#include "settings.h"  // SCREEN_TIMEOUT_MIN, lastTouchTime, settingsIsScreenOn, ...
#include "display.h"
#include "touch.h"
#include "ui.h"
#include "network.h"
#include "inverter.h"
#include "led.h"
#include "batt_low.h"
#include <lvgl.h>

const int BOOT_BTN_PIN = 0;
const uint32_t BOOT_LONG_PRESS_MS = 800;
const uint32_t REQUEST_TIMEOUT_MS = 4000;
const uint32_t POLL_INTERVAL_MS = 5000;
const uint32_t SLEEP_POLL_INTERVAL_MS = 30000;  // экран погашен: редкий опрос, только чтобы следить за сетью

// Наличие внешней сети по последнему успешному ответу. UNKNOWN — ответов ещё не было.
enum GridState { GRID_UNKNOWN, GRID_ON, GRID_OFF };
static GridState gridState = GRID_UNKNOWN;
static uint32_t gridCheckedSuccessTs = 0;  // какой успешный ответ уже учтён

// Тревога: смена состояния сети, пока экран погашен. Экран формально остаётся «выключенным»
// (settingsIsScreenOn() == false), горит только приглушённая подсветка — поэтому касание
// идёт по обычному пути пробуждения в touch.cpp: обычная яркость, касание не уходит в LVGL.
// Низкий заряд без света (batt_low): BATT_LOW — ≤ BATT_LOW_WARN_SOC, BATT_CRIT — ≤ BATT_LOW_CRIT_SOC.
enum AlarmMode { ALARM_NONE, ALARM_GRID_LOST, ALARM_GRID_RESTORED, ALARM_BATT_LOW, ALARM_BATT_CRIT };
static AlarmMode alarmMode = ALARM_NONE;
static uint32_t alarmStart = 0;
static uint32_t alarmAutoOffMs = 0;  // через сколько тревога гаснет сама, 0 — горит до касания
const int ALARM_BRIGHTNESS_PCT = 50;                 // подсветка тревоги — половина полной яркости
const uint32_t ALARM_RESTORED_SHOW_MS = 2 * 60000;   // «сеть вернулась» гаснет сама через 2 мин
// «Сеть пропала» сначала мигает (полпериода горит, полпериода погашена), потом горит ровно.
const uint32_t ALARM_BLINK_HALF_MS = 500;
const uint32_t ALARM_BLINK_MS = 60000;
static bool alarmBlinking = false;   // идёт мигание
static bool alarmBlinkLit = true;    // текущая фаза мигания: подсветка горит

/**
 * Включить тревогу: приглушённая подсветка и вкладка Flow. Новая тревога заменяет текущую.
 * «Сеть пропала» и заряд ≤ 15 % мигают 60 с и горят до касания; «сеть вернулась» и заряд ≤ 20 %
 * гаснут сами через 2 мин. Но если заряд ≤ 20 % пришёл, пока горит тревога до касания
 * («сеть пропала»), он тоже мигает и горит до касания — иначе та тревога погасла бы через 2 мин.
 */
static void alarmStartMode(AlarmMode mode) {
    bool untilTouchActive = alarmMode != ALARM_NONE && alarmAutoOffMs == 0;
    switch (mode) {
        case ALARM_GRID_LOST:
        case ALARM_BATT_CRIT:
            alarmBlinking = true;
            alarmAutoOffMs = 0;
            break;
        case ALARM_BATT_LOW:
            alarmBlinking = untilTouchActive;
            alarmAutoOffMs = untilTouchActive ? 0 : ALARM_RESTORED_SHOW_MS;
            break;
        default:  // ALARM_GRID_RESTORED
            alarmBlinking = false;
            alarmAutoOffMs = ALARM_RESTORED_SHOW_MS;
            break;
    }
    alarmMode = mode;
    alarmStart = millis();
    alarmBlinkLit = true;
    int pct = ALARM_BRIGHTNESS_PCT;
    backlightSet(pct);
    uiSetTab(UI_TAB_FLOW);
    String name = mode == ALARM_GRID_LOST ? "grid lost"
                : mode == ALARM_GRID_RESTORED ? "grid restored"
                : "batt " + String(mode == ALARM_BATT_CRIT ? BATT_LOW_CRIT_SOC : BATT_LOW_WARN_SOC) + "%";
    Serial.printf("[%lu] Alarm: %s, backlight %d%%%s\n", (unsigned long)millis(), name.c_str(), pct,
                  alarmAutoOffMs == 0 ? ", until touch" : "");
}

/** Сопровождение тревоги в loop(): касание/BOOT — тревога увидена; самогаснущую гасим по времени. */
static void alarmCheck() {
    if (alarmMode == ALARM_NONE) return;
    if (settingsIsScreenOn()) {
        // Разбудили касанием или BOOT: обычный рабочий режим, яркость уже выставил touch/BOOT.
        alarmMode = ALARM_NONE;
        alarmBlinking = false;
        Serial.printf("[%lu] Alarm: acknowledged\n", (unsigned long)millis());
        return;
    }
    if (alarmBlinking) {
        // Без delay(): фаза считается от начала тревоги, подсветка меняется только на переходах.
        uint32_t elapsed = millis() - alarmStart;
        bool lit;
        if (elapsed >= ALARM_BLINK_MS) {
            alarmBlinking = false;
            lit = true;
            Serial.printf("[%lu] Alarm: blink done, steady\n", (unsigned long)millis());
        } else {
            lit = (elapsed / ALARM_BLINK_HALF_MS) % 2 == 0;
        }
        if (lit != alarmBlinkLit) {
            alarmBlinkLit = lit;
            backlightSet(lit ? ALARM_BRIGHTNESS_PCT : 0);
        }
    }
    if (alarmAutoOffMs > 0 && millis() - alarmStart > alarmAutoOffMs) {
        alarmMode = ALARM_NONE;
        backlightSet(0);
        Serial.printf("[%lu] Alarm: done, backlight off\n", (unsigned long)millis());
    }
}

/**
 * Сейчас тихие часы? Интервал [NIGHT_FROM_HOUR, NIGHT_TO_HOUR) по местному времени, может переходить
 * через полночь (23–07). Время ещё не синхронизировано по NTP — не ночь: лучше лишний раз разбудить.
 * getLocalTime(…, 0) не ждёт синхронизации, loop() не блокируется.
 */
static bool isNightNow() {
    if (NIGHT_FROM_HOUR < 0 || NIGHT_FROM_HOUR == NIGHT_TO_HOUR) return false;
    struct tm t;
    if (!getLocalTime(&t, 0)) return false;
    int h = t.tm_hour;
    if (NIGHT_FROM_HOUR < NIGHT_TO_HOUR) return h >= NIGHT_FROM_HOUR && h < NIGHT_TO_HOUR;
    return h >= NIGHT_FROM_HOUR || h < NIGHT_TO_HOUR;
}

static uint32_t bootPressStart = 0;
static bool bootLongPressTriggered = false;
static uint32_t lastTimeoutLog = 0;  // не спамить Serial при постоянных таймаутах
const uint32_t TIMEOUT_LOG_INTERVAL_MS = 60000;  // выводить "Modbus timeout" не чаще раза в минуту
const uint32_t STARTUP_TIMEOUT_LOG_INTERVAL_MS = 5000;  // на старте логировать чаще для диагностики

/**
 * Следит за сетью по каждому новому успешному ответу инвертора (и при погашенном экране).
 * Таймаут и битый кадр не обновляют lastSuccessTimestamp, поэтому состояние не меняют:
 * молчание инвертора не значит, что света нет.
 */
static void gridCheckState() {
    uint32_t ts = inverterGetLastSuccessTimestamp();
    if (ts == 0 || ts == gridCheckedSuccessTs) return;
    gridCheckedSuccessTs = ts;

    float v = inverterGetGridVolts();
    GridState now = (v < GRID_OFF_VOLTS) ? GRID_OFF : GRID_ON;
    if (now == gridState) return;

    if (gridState == GRID_UNKNOWN) {
        // Первый ответ после загрузки только запоминает состояние, это не событие.
        Serial.printf("[%lu] Grid: initial %s (%.1fV)\n", (unsigned long)millis(),
                      now == GRID_ON ? "ON" : "OFF", v);
    } else {
        Serial.printf("[%lu] Grid: %s (%.1fV), screen %s\n", (unsigned long)millis(),
                      now == GRID_ON ? "RESTORED" : "LOST", v, settingsIsScreenOn() ? "on" : "off");
        // При включённом экране хватает вышки на Flow; тревога — только если экран погашен
        // (или уже идёт тревога: тогда она перезапускается с новым состоянием).
        if (!settingsIsScreenOn()) {
            if (isNightNow()) {
                // Тихие часы: экран не будим. Тревога, горевшая с вечера, стала неактуальной — гасим.
                Serial.printf("[%lu] Alarm: suppressed (night %02d-%02d)\n", (unsigned long)millis(),
                              NIGHT_FROM_HOUR, NIGHT_TO_HOUR);
                if (alarmMode != ALARM_NONE) {
                    alarmMode = ALARM_NONE;
                    alarmBlinking = false;
                    backlightSet(0);
                    Serial.printf("[%lu] Alarm: off, backlight off\n", (unsigned long)millis());
                }
            } else {
                alarmStartMode(now == GRID_OFF ? ALARM_GRID_LOST : ALARM_GRID_RESTORED);
            }
        }
    }
    gridState = now;
}

/**
 * Тревога по низкому заряду без света: только когда уровень batt_low вырос (20 % → 15 %),
 * экран погашен и сейчас не тихие часы. При горящем экране хватает красного заряда на Flow.
 * Снижение уровня (свет вернулся, батарея подзарядилась) тревогу не вызывает.
 */
static uint8_t battAlarmLevel = 0;  // уровень, по которому тревога уже решена

static void battAlarmCheck() {
    uint8_t lvl = battLowGetLevel();
    if (lvl == battAlarmLevel) return;
    bool rising = lvl > battAlarmLevel;
    battAlarmLevel = lvl;
    if (!rising || settingsIsScreenOn()) return;
    if (isNightNow()) {
        // Тихие часы: экран не будим, светодиод сигналит и так. Утром тревога не догоняет.
        Serial.printf("[%lu] Alarm: batt suppressed (night %02d-%02d)\n", (unsigned long)millis(),
                      NIGHT_FROM_HOUR, NIGHT_TO_HOUR);
        return;
    }
    alarmStartMode(lvl == 2 ? ALARM_BATT_CRIT : ALARM_BATT_LOW);
}

void setup() {
    Serial.begin(115200);
    ledInit();  // сразу мигает красным: связи с инвертором ещё нет
    pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
    Serial.println("BOOT btn: GPIO0, hold ~0.8s -> Settings");

    displayInit();
    backlightInit();
    touchInit();
    lvglInit();
    touchRegisterLvglIndev();

    settingsLoad();
    backlightSet(settingsGetBrightness());

    uiBuild();
    // Коротко: строка статуса ~266 px, имя точки доступа должно влезть целиком.
    uiSetStatusText("WiFi AP: Deye_Monitor_ESP32_IoT");
    for (int i = 0; i < 20; i++) { lv_timer_handler(); delay(50); }

    inverterSetCallbacks(uiShowLoader, uiUpdate);
    networkSetup(uiSetStatusText);
    settingsTouchReset();

    uiSetStatusText("WiFi Connected!");
}

void loop() {
    lv_timer_handler();

    // BOOT: долгое нажатие -> вкладка Settings
    bool bootPressed = (digitalRead(BOOT_BTN_PIN) == LOW);
    if (bootPressed) {
        if (bootPressStart == 0)
            bootPressStart = millis();
        else if (!bootLongPressTriggered && (millis() - bootPressStart > BOOT_LONG_PRESS_MS)) {
            bootLongPressTriggered = true;
            if (!settingsIsScreenOn()) {
                settingsSetScreenOn(true);
                settingsTouchReset();
                backlightSet(settingsGetBrightness());
                inverterSetLastUpdate(0);
            }
            uiSetTab(UI_TAB_SETTINGS);
            Serial.println("BOOT: Settings");
        }
    } else {
        bootPressStart = 0;
        bootLongPressTriggered = false;
    }

    // Таймаут экрана: при отсутствии касаний N минут — гасим подсветку (экран «выключен»).
    // Пробуждение: касание обновляет lastTouchTime в touch.cpp и включает подсветку.
    if (SCREEN_TIMEOUT_MIN > 0 && settingsIsScreenOn()) {
        if (millis() - lastTouchTime > (uint32_t)(SCREEN_TIMEOUT_MIN * 60 * 1000)) {
            settingsSetScreenOn(false);
            backlightSet(0);
        }
    }

    inverterHandleResponse();
    gridCheckState();
    battLowUpdate();
    battAlarmCheck();
    ledUpdate();
    alarmCheck();
    networkCheckReconnect();

    if (inverterIsRequestSent() && (millis() - inverterGetRequestTimestamp() > REQUEST_TIMEOUT_MS)) {
        uiShowLoader(false);
        uint32_t logInterval = (inverterGetLastSuccessTimestamp() == 0)
                                   ? STARTUP_TIMEOUT_LOG_INTERVAL_MS
                                   : TIMEOUT_LOG_INTERVAL_MS;
        if (millis() - lastTimeoutLog >= logInterval) {
            Serial.printf("[%lu] Error: Modbus response timeout (no reply from inverter)\n", (unsigned long)millis());
            lastTimeoutLog = millis();
        }
        inverterStopClient();
        inverterSetLastUpdate(millis());
    }

    // Опрос Modbus не на вкладке Settings. Экран включён или идёт тревога — раз в 5 с;
    // погашен — раз в 30 с и только основной блок (нужно напряжение сети для gridCheckState).
    const bool fastPoll = settingsIsScreenOn() || alarmMode != ALARM_NONE;
    const uint32_t pollInterval = fastPoll ? POLL_INTERVAL_MS : SLEEP_POLL_INTERVAL_MS;
    if (lv_tabview_get_tab_act(uiGetTabview()) != UI_TAB_SETTINGS &&
        (millis() - inverterGetLastUpdate() > pollInterval)) {
        inverterSetLastUpdate(millis());
        inverterRequestData(!fastPoll);
    }

    delay(5);
}
