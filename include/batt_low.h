#ifndef BATT_LOW_H
#define BATT_LOW_H

#include <stdint.h>

/**
 * Низкий заряд батареи при отключённом свете (обе прошивки).
 * Уровень: 0 — норма, 1 — заряд ≤ BATT_LOW_WARN_SOC, 2 — ≤ BATT_LOW_CRIT_SOC.
 * Считается только по новым успешным ответам; при свете уровень 0.
 * Снижается, только когда заряд поднялся на BATT_LOW_HYST выше порога (не мигает на границе).
 */
void battLowUpdate();
uint8_t battLowGetLevel();

#endif
