#ifndef CONFIG_H
#define CONFIG_H

#include <Arduino.h>

// --- ПИНЫ ПЛАТЫ CYD ---
// Тачскрин XPT2046
#define XPT2046_IRQ 36
#define XPT2046_MOSI 32
#define XPT2046_MISO 39
#define XPT2046_CLK 25
#define XPT2046_CS 33

// RGB Светодиод на задней стороне платы (инвертированная логика: LOW = горит)
#define CYD_LED_RED 4
#define CYD_LED_GREEN 16
#define CYD_LED_BLUE 17

// Датчик освещенности
#define CYD_LDR 34

// --- ПРОШИВКА: основной монитор или мини-модуль (мини переопределяет в platformio.ini) ---
#ifndef FW_NAME
#define FW_NAME "Deye_Monitor"
#endif
// Точка доступа WiFiManager для первой настройки
#ifndef WIFI_AP_NAME
#define WIFI_AP_NAME "Deye_Monitor_ESP32_IoT"
#endif

// --- НАСТРОЙКИ DEYE (Значения по умолчанию) ---
#define DEFAULT_INVERTER_IP   "192.168.1.100"
#define DEFAULT_INVERTER_PORT 8899
#define DEFAULT_INVERTER_SN   12345678
#define DEFAULT_TIMEZONE_HOUR 4
#define DEFAULT_DST_ENABLED   false

// Номинальная мощность инвертора, W — предел шкал-дуг на вкладке Flow (как 5.0 kW на панели Deye).
// Задаётся в портале WiFiManager, допустимо 1..50 kW.
#define DEFAULT_INVERTER_POWER_W 5000
#define INVERTER_POWER_MIN_W     1000
#define INVERTER_POWER_MAX_W     50000

// Напряжение сети ниже 10 V — внешней сети нет: красная опора на Flow, тревога во сне.
#define GRID_OFF_VOLTS 10.0f

// Светодиод (основной монитор): выше GRID_HIGH_VOLTS и |мощность сети| < GRID_IDLE_WATTS —
// инвертор отключился от сети по перенапряжению, светодиод красный. Проверяется после жёлтого:
// если при этом дом питается от батареи, горит жёлтый, красный остаётся для случая днём от солнца.
#define GRID_HIGH_VOLTS 245.0f
#define GRID_IDLE_WATTS 20
// Жёлтый: свет есть, но батарея разряжается сильнее BATT_DRAIN_ON_W дольше BATT_DRAIN_HOLD_MS.
// Снимается, когда разряд ниже BATT_DRAIN_OFF_W (гистерезис, чтобы не мигало на пороге).
#define BATT_DRAIN_ON_W     100
#define BATT_DRAIN_OFF_W    50
#define BATT_DRAIN_HOLD_MS  30000
// Низкий заряд при отключённом свете (batt_low.cpp). Инвертор отключает батарею на 10 %,
// «Low battery» у него на 18 %: предупреждение 20 %, критично 15 %. Сброс — на BATT_LOW_HYST выше порога.
#define BATT_LOW_WARN_SOC   20
#define BATT_LOW_CRIT_SOC   15
#define BATT_LOW_HYST       3
// Прогноз времени работы от батареи внизу Flow (только при разряде). Ёмкость и SOC отключения
// читаются из инвертора (регистры 204, 217); пока не прочитаны — значения ниже (2 × 5 kWh, 10 %).
// Ёмкость в Ah переводится в Wh по номинальному напряжению LiFePO4 16S.
#define BATT_CAPACITY_WH    10000
#define BATT_CUTOFF_SOC     10
#define BATT_NOMINAL_V      51.2f
// Яркость RGB-светодиода 0..255 (около 20 %)
#define LED_LEVEL 50
// Зелёная составляющая жёлтого: зелёный кристалл на глаз ярче красного, при равных долях
// жёлтый уходит в зелень. Меньше — оранжевее, больше — зеленее.
#define LED_YELLOW_GREEN 12

// Тихие часы: с NIGHT_FROM до NIGHT_TO (часы 0..23) тревога о сети не будит экран.
// -1 в NIGHT_FROM — тихие часы выключены.
#define DEFAULT_NIGHT_FROM_HOUR -1
#define DEFAULT_NIGHT_TO_HOUR   7

    // --- КАРТА РЕГИСТРОВ ---
    // Блок 70..191: с 70 начинаются суточные счётчики (заряд батареи, сеть, нагрузка).
    // 122 регистра — в пределах 125 на запрос Modbus, ответ ~275 байт в буфере 512.
    const uint16_t REG_BLOCK_START = 70;
    const uint16_t REG_BLOCK_LEN   = 122;
    const uint16_t ADDR_DAY_BATT_CHARGE    = 70;   // заряд батареи за сутки, /10 kWh
    const uint16_t ADDR_DAY_BATT_DISCHARGE = 71;   // разряд батареи за сутки, /10 kWh
    const uint16_t ADDR_DAY_GRID_BUY    = 76;   // куплено из сети за сутки, /10 kWh
    const uint16_t ADDR_DAY_LOAD_ENERGY = 84;   // потребление нагрузки за сутки, /10 kWh

    // Вне блока: 62..191 — 130 регистров, больше 125 на запрос. Читается отдельным запросом
    // раз в GEN_ENERGY_INTERVAL_MS вместо очередного опроса блока.
    const uint16_t ADDR_DAY_GEN_ENERGY  = 62;   // от генератора (порт GEN) за сутки, /10 kWh
    const uint32_t GEN_ENERGY_INTERVAL_MS = 60000;

    // Настройки батареи (вне блока): 204..217 одним запросом вместо очередного опроса блока.
    // Раз в час; пока не прочитаны — повтор раз в 5 минут.
    const uint16_t ADDR_BATT_CAPACITY_AH  = 204;  // ёмкость батареи, Ah
    const uint16_t ADDR_BATT_OPER_MODE    = 213;  // режим батареи: 0 по напряжению, 1 по ёмкости (%), 2 без батареи
    const uint16_t BATT_OPER_MODE_SOC     = 1;    // проверено на инверторе: Batt Shutdown в %, в регистре 1
    const uint16_t ADDR_BATT_SHUTDOWN_SOC = 217;  // SOC отключения батареи, %
    const uint16_t BATT_CFG_LEN = ADDR_BATT_SHUTDOWN_SOC - ADDR_BATT_CAPACITY_AH + 1;
    const uint32_t BATT_CFG_INTERVAL_MS = 3600000;
    const uint32_t BATT_CFG_RETRY_MS    = 300000;

    const uint16_t ADDR_DAY_PV_ENERGY   = 108;
    const uint16_t ADDR_PV1_VOLTAGE     = 109;
    const uint16_t ADDR_PV1_CURRENT     = 110;
    const uint16_t ADDR_PV2_VOLTAGE     = 111;
    const uint16_t ADDR_PV2_CURRENT     = 112;
    const uint16_t ADDR_GEN_POWER       = 166;  // порт GEN (генератор / AC couple), W
    const uint16_t ADDR_GRID_POWER      = 169;
    const uint16_t ADDR_EXT_CT_POWER    = 172;  // сеть по внешнему CT (ввод дома), signed
    const uint16_t ADDR_GRID_VOLTAGE    = 150;
    const uint16_t ADDR_LOAD_POWER      = 178;
    const uint16_t ADDR_BATT_TEMP       = 182;
    const uint16_t ADDR_BATT_VOLTAGE    = 183;
    const uint16_t ADDR_BATT_SOC        = 184;
    const uint16_t ADDR_PV1_POWER       = 186;
    const uint16_t ADDR_PV2_POWER       = 187;
    const uint16_t ADDR_BATT_POWER      = 190;
    const uint16_t ADDR_BATT_CURRENT    = 191;

#endif