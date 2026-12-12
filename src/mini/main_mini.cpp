/**
 * Deye Mini — упрощённое табло для другой комнаты (та же плата CYD).
 * Сам опрашивает логгер Solarman, реже основного монитора. Общие модули: display, touch,
 * network, inverter, settings, ui_settings.
 */
#include <Arduino.h>
#include <lvgl.h>
#include "config.h"
#include "settings.h"
#include "display.h"
#include "touch.h"
#include "network.h"
#include "inverter.h"
#include "ui_mini.h"
#include "led.h"
#include "batt_low.h"

const int BOOT_BTN_PIN = 0;
const uint32_t BOOT_LONG_PRESS_MS = 800;
const uint32_t REQUEST_TIMEOUT_MS = 4000;
// Логгер опрашивает и основной монитор (раз в 5 с) — мини ходит реже, чтобы меньше мешать.
const uint32_t MINI_POLL_INTERVAL_MS = 15000;
// До первого успешного ответа — чаще, чтобы табло заполнилось сразу после включения.
const uint32_t MINI_STARTUP_POLL_INTERVAL_MS = 5000;
const uint32_t TIMEOUT_LOG_INTERVAL_MS = 60000;
// Ночь (Settings → Night): экран погашен, касание или BOOT включают его на минуту.
const uint32_t NIGHT_WAKE_MS = 60000;
const uint32_t NIGHT_POLL_INTERVAL_MS = 30000;  // экран погашен — опрос реже, состояние сети всё равно отслеживается

static uint32_t bootPressStart = 0;
static bool bootLongPressTriggered = false;
static uint32_t lastTimeoutLog = 0;
static bool night = false;
static uint32_t lastNightCheck = 0;
static int appliedBacklight = -1;  // последняя выставленная яркость, чтобы не дёргать PWM каждый цикл

/**
 * Сейчас тихие часы? Как isNightNow() в main.cpp основного: [NIGHT_FROM_HOUR, NIGHT_TO_HOUR),
 * может переходить через полночь. Время не синхронизировано — не ночь (экран лучше пусть горит).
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

/** Раз в секунду: начало/конец ночи и гашение экрана через минуту после касания ночью. */
static void nightCheck() {
    if (millis() - lastNightCheck < 1000) return;
    lastNightCheck = millis();
    bool now = isNightNow();
    if (now != night) {
        night = now;
        settingsSetScreenOn(!night);
        if (!night) inverterSetLastUpdate(0);  // утро: сразу свежие данные
        Serial.printf("[%lu] Night: %s\n", (unsigned long)millis(), night ? "start, screen off" : "end, screen on");
    } else if (night && settingsIsScreenOn() && millis() - lastTouchTime > NIGHT_WAKE_MS) {
        settingsSetScreenOn(false);
        Serial.printf("[%lu] Night: screen off\n", (unsigned long)millis());
    }
}

/**
 * Подсветка в одном месте: погашен — 0, тревога — 100 %, иначе Brightness из Settings.
 * Ночью тревога экран не будит: при погашенном экране остаётся 0, красный экран виден после касания.
 */
static void applyBacklight() {
    int level = !settingsIsScreenOn() ? 0 : (uiMiniAlarmActive() ? 100 : settingsGetBrightness());
    if (level != appliedBacklight) {
        appliedBacklight = level;
        backlightSet(level);
    }
}

void setup() {
    Serial.begin(115200);
    ledInit();  // сразу мигает красным: связи с инвертором ещё нет
    pinMode(BOOT_BTN_PIN, INPUT_PULLUP);
    Serial.printf("%s: BOOT hold ~0.8s -> Settings\n", FW_NAME);

    displayInit();
    backlightInit();
    touchInit();
    lvglInit();
    touchRegisterLvglIndev();

    settingsLoad();
    // Табло горит всегда, гаснет только ночью: таймаут экрана из NVS здесь не применяется.
    settingsSetScreenOn(true);
    backlightSet(settingsGetBrightness());

    uiMiniBuild();
    uiMiniSetStatusText("WiFi AP: " WIFI_AP_NAME);
    for (int i = 0; i < 20; i++) { lv_timer_handler(); delay(50); }

    inverterSetCallbacks(nullptr, uiMiniUpdate);
    networkSetup(uiMiniSetStatusText);
    settingsTouchReset();

    uiMiniSetStatusText("WiFi Connected!");
    uiMiniStartStatusTimer();
}

void loop() {
    lv_timer_handler();

    // BOOT: долгое нажатие -> Settings
    bool bootPressed = (digitalRead(BOOT_BTN_PIN) == LOW);
    if (bootPressed) {
        if (bootPressStart == 0)
            bootPressStart = millis();
        else if (!bootLongPressTriggered && (millis() - bootPressStart > BOOT_LONG_PRESS_MS)) {
            bootLongPressTriggered = true;
            if (!settingsIsScreenOn()) {  // ночью BOOT будит экран, как касание
                settingsSetScreenOn(true);
                inverterSetLastUpdate(0);
            }
            settingsTouchReset();
            uiMiniSetTab(MINI_TAB_SETTINGS);
            Serial.println("BOOT: Settings");
        }
    } else {
        bootPressStart = 0;
        bootLongPressTriggered = false;
    }

    nightCheck();
    inverterHandleResponse();
    applyBacklight();  // после ответа: тревога могла начаться или закончиться
    battLowUpdate();
    ledUpdate();       // светодиод горит всегда, и ночью тоже
    networkCheckReconnect();

    // Таймаут ответа: обязательно inverterStopClient(), иначе isRequestSent не сбросится и опрос встанет.
    if (inverterIsRequestSent() && (millis() - inverterGetRequestTimestamp() > REQUEST_TIMEOUT_MS)) {
        if (millis() - lastTimeoutLog >= TIMEOUT_LOG_INTERVAL_MS || lastTimeoutLog == 0) {
            Serial.printf("[%lu] Error: Modbus response timeout (no reply from inverter)\n", (unsigned long)millis());
            lastTimeoutLog = millis();
        }
        inverterStopClient();
        inverterSetLastUpdate(millis());
    }

    // Опрос только основного блока (энергия генератора табло не нужна), не на вкладке Settings.
    uint32_t pollInterval = settingsIsScreenOn() ? MINI_POLL_INTERVAL_MS : NIGHT_POLL_INTERVAL_MS;
    if (inverterGetLastSuccessTimestamp() == 0) pollInterval = MINI_STARTUP_POLL_INTERVAL_MS;
    if (!uiMiniIsSettings() && (millis() - inverterGetLastUpdate() > pollInterval)) {
        inverterSetLastUpdate(millis());
        inverterRequestData(true);
    }

    delay(5);
}
