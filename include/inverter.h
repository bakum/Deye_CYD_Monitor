#ifndef INVERTER_H
#define INVERTER_H

#include <Arduino.h>
#include <WiFiClient.h>

/** Колбэк: показать/скрыть индикатор загрузки. */
typedef void (*InverterShowLoaderFn)(bool show);

/** Колбэк: обновить UI после получения данных. */
typedef void (*InverterUpdateUiFn)(void);

/** Установить колбэки (вызвать из main после создания UI). */
void inverterSetCallbacks(InverterShowLoaderFn showLoader, InverterUpdateUiFn updateUi);

/** Отправить запрос к инвертору (Solarman V5 + Modbus).
 *  blockOnly = true — только основной блок, без суточной энергии генератора
 *  (во сне: каждый редкий опрос должен приносить напряжение сети). */
void inverterRequestData(bool blockOnly = false);

/** Обработать входящие данные; при успешном разборе вызывает updateUi и showLoader(false). */
void inverterHandleResponse();

/** Закрыть TCP-соединение (при таймауте или переподключении Wi‑Fi). */
void inverterStopClient();

bool inverterIsRequestSent();
uint32_t inverterGetRequestTimestamp();
uint32_t inverterGetLastUpdate();
void inverterSetLastUpdate(uint32_t t);

/** Время последнего успешного разбора ответа (millis). 0 = ещё не было успешных ответов. */
uint32_t inverterGetLastSuccessTimestamp();

// --- Геттеры данных инвертора для UI ---
uint16_t inverterGetBattSOC();
float inverterGetBattVolts();
float inverterGetBattTemp();
float inverterGetBattCurrent();
int16_t inverterGetBattPower();
int16_t inverterGetGridPower();
/** Мощность с порта GEN (генератор), W: > 0 — генератор отдаёт мощность. */
int16_t inverterGetGenPower();
/** Энергия от генератора за сутки, kWh (регистр 62, обновляется раз в минуту). */
float inverterGetDayGenEnergy();
/** Настройки батареи из инвертора (регистры 204..217, раз в час) прочитаны и правдоподобны. */
bool inverterHasBattConfig();
/** Ёмкость батареи, Ah (регистр 204). Действительна при inverterHasBattConfig(). */
uint16_t inverterGetBattCapacityAh();
/** SOC отключения батареи, % (регистр 217). Действительна при inverterHasBattConfig(). */
uint16_t inverterGetBattShutdownSoc();
/** Режим батареи (регистр 213): по напряжению / по ёмкости / без батареи; коды сверить по логу. */
uint16_t inverterGetBattOperMode();
/** Нагрузка на стороне сети (до инвертора), W: внешний CT − внутренний, не меньше 0. */
uint16_t inverterGetHomePower();
float inverterGetGridVolts();
uint16_t inverterGetLoadPower();
float inverterGetPv1Volts();
float inverterGetPv1Current();
uint16_t inverterGetPv1Power();
float inverterGetPv2Volts();
float inverterGetPv2Current();
uint16_t inverterGetPv2Power();
uint32_t inverterGetPvTotalPower();
float inverterGetDayPvEnergy();
/** Куплено из сети за сутки, kWh (регистр 76). */
float inverterGetDayGridBuy();
/** Потребление нагрузки за сутки, kWh (регистр 84). */
float inverterGetDayLoadEnergy();
/** Заряд / разряд батареи за сутки, kWh (регистры 70 / 71). */
float inverterGetDayBattCharge();
float inverterGetDayBattDischarge();

#endif
