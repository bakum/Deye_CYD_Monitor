/**
 * Уровень низкого заряда батареи при отключённом свете (обе прошивки).
 * Пороги в config.h подобраны под настройки инвертора: отключение батареи 10 %, Low battery 18 %.
 */
#include <Arduino.h>
#include "config.h"
#include "batt_low.h"
#include "inverter.h"

static uint8_t level = 0;
static uint32_t lastSeenOk = 0;  // метка ответа, по которому уровень уже посчитан

void battLowUpdate() {
    uint32_t lastOk = inverterGetLastSuccessTimestamp();
    if (lastOk == 0 || lastOk == lastSeenOk) return;  // нового ответа нет — уровень не трогаем
    lastSeenOk = lastOk;

    float v = inverterGetGridVolts();
    uint16_t soc = inverterGetBattSOC();
    uint8_t lvl = level;
    if (v >= GRID_OFF_VOLTS) {
        lvl = 0;  // свет есть — низкий заряд не тревога, батарею заряжает сеть или так задумано в TOU
    } else {
        if (soc <= BATT_LOW_CRIT_SOC) lvl = 2;
        else if (soc <= BATT_LOW_WARN_SOC && lvl < 1) lvl = 1;
        if (lvl == 2 && soc >= BATT_LOW_CRIT_SOC + BATT_LOW_HYST) lvl = 1;
        if (lvl == 1 && soc >= BATT_LOW_WARN_SOC + BATT_LOW_HYST) lvl = 0;
    }
    if (lvl == level) return;
    level = lvl;
    if (level == 0) Serial.printf("[%lu] Batt low: off (SOC %u%%, grid %.1fV)\n", (unsigned long)millis(), soc, v);
    else Serial.printf("[%lu] Batt low: level %u, <= %d%% (SOC %u%%)\n", (unsigned long)millis(), level,
                       level == 2 ? BATT_LOW_CRIT_SOC : BATT_LOW_WARN_SOC, soc);
}

uint8_t battLowGetLevel() { return level; }
