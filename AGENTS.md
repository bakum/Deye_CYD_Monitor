# Deye CYD Monitor — правила для AI-агентов

Общий файл для Cursor и Claude Code (`CLAUDE.md` импортирует его). Правила проекта меняем **только здесь**.

## Проект

Прошивка для **ESP32-2432S028 (CYD, «Cheap Yellow Display»)**: по Wi‑Fi опрашивает гибридный инвертор **Deye** через логгер Solarman (протокол **Solarman V5**, внутри Modbus RTU, TCP-порт 8899) и показывает данные батареи, сети, нагрузки и солнечных панелей на экране 320×240 с тачем.

В проекте **две прошивки** на одной и той же плате:
- **основной монитор** (env `cyd`): вкладки Flow, Battery, Grid, Solar, Settings;
- **мини-модуль** (env `cyd_mini`): табло для другой комнаты (нагрузка, мощность сети и солнце в первой строке из трёх ячеек, заряд и температура батареи, напряжение сети), красный экран на весь дисплей при отключении света, ночью гаснет. Сам опрашивает тот же логгер. Общие модули: display, touch, network, inverter, settings, ui_settings, led, batt_low.

**Только однофазные гибриды Deye (серия LP1).** Трёхфазные (LP3/HP3) будут отдельной прошивкой. В этот проект поддержку трёх фаз, профили инверторов и вторую карту регистров не добавлять.

- Железо: дисплей ILI9341 у основного, **ST7789** у платы мини (CYD «2USB»: USB-C + micro-USB; флаги `ST7789_DRIVER`, `TFT_RGB_ORDER=TFT_BGR`, `TFT_INVERSION_OFF` в `env:cyd_mini`; с драйвером ILI9341 цвета инвертированы или блёклые) (TFT_eSPI, пины в `platformio.ini`, rotation 1, подсветка на GPIO21 через PWM), тач XPT2046 (отдельная шина HSPI, пины в `include/config.h`), кнопка BOOT (GPIO0: долгое нажатие открывает Settings).
- Стек: PlatformIO, framework Arduino, `lvgl@^8.3` (API v8, **не v9**), `TFT_eSPI`, `WiFiManager`, `XPT2046_Touchscreen` (из git).
- Конфигурация TFT/LVGL задаётся только через `build_flags` в `platformio.ini` (`USER_SETUP_LOADED`, `LV_CONF_SKIP`), отдельных `User_Setup.h` и `lv_conf.h` нет. Шрифты Montserrat включаются там же флагами `LV_FONT_MONTSERRAT_*`.
- Разметка флеш-памяти `min_spiffs.csv` (LVGL занимает много места).

## Карта кода

| Модуль | Ответственность | Ключевые функции |
|---|---|---|
| `src/main.cpp` | `setup()` и `loop()`: BOOT, таймаут экрана, таймаут запроса, интервал опроса, слежение за сетью | `gridCheckState`, константы `REQUEST_TIMEOUT_MS=4000`, `POLL_INTERVAL_MS=5000`, `SLEEP_POLL_INTERVAL_MS=30000` |
| `src/display.cpp` | TFT, LVGL draw buffer и flush, подсветка | `displayInit`, `lvglInit`, `backlightSet` |
| `src/touch.cpp` | XPT2046 → LVGL indev, пробуждение экрана касанием | `touchInit`, `touchRegisterLvglIndev` |
| `src/network.cpp` | WiFiManager (портал `WIFI_AP_NAME`: `Deye_Monitor_ESP32_IoT` у основного, `Deye_Mini_ESP32` у мини; поля IP/порт/SN/SlaveID/TZ/DST/мощность инвертора), ретраи, NTP, reconnect | `networkSetup`, `networkCheckReconnect`, `networkApplyTimeConfig` |
| `src/inverter.cpp` | кадр Solarman V5, разбор ответа, данные инвертора | `inverterRequestData`, `inverterHandleResponse`, геттеры `inverterGet*` |
| `src/settings.cpp` | NVS (Preferences), глобальные настройки (`INVERTER_IP`, `INVERTER_SN`, `INVERTER_SLAVE_ID`, `TIMEZONE_HOUR`, `DST_ENABLED`, `SCREEN_TIMEOUT_MIN`…) | `settingsLoad`, `settingsSave*` |
| `src/ui.cpp` | LVGL TabView: Flow (схема потоков), Battery, Grid, Solar, Settings (скрыта в таббаре), статус-бар | `uiBuild`, `uiUpdate`, `uiUpdateStatusBar` |
| `src/led.cpp` | обе прошивки: RGB-светодиод на задней стороне (LEDC каналы 1–2, мигание от `Ticker`), цвет по последнему успешному ответу | `ledInit`, `ledUpdate` |
| `src/batt_low.cpp` | обе прошивки: уровень низкого заряда без света (≤ 20 % / ≤ 15 %, гистерезис 3 %, пороги в `config.h` под настройки инвертора); по нему светодиод, тревога экраном основного, строка BATT у мини | `battLowUpdate`, `battLowGetLevel` |
| `src/ui_settings.cpp` | экран Settings, общий для обеих прошивок: Brightness, Timeout (только у основного), Timezone, Night, Reboot, Reset WiFi | `uiBuildSettings(tab, showTimeout)` |
| `src/mini/main_mini.cpp` | мини: `setup()`/`loop()`, BOOT, таймаут запроса, опрос 15 с (ночью 30 с), ночь, подсветка в одном месте | `isNightNow`, `nightCheck`, `applyBacklight` |
| `src/mini/ui_mini.cpp` | мини: табло из трёх строк, скрытая Settings, экран тревоги «GRID OFF» / «GRID ON», серые значения при старых данных | `uiMiniBuild`, `uiMiniUpdate`, `gridCheckState`, `alarmTick` |
| `include/config.h` | пины CYD, `FW_NAME` и `WIFI_AP_NAME` (мини переопределяет флагами), дефолты инвертора, **карта регистров** (`REG_BLOCK_START/LEN`, `ADDR_*`) | — |

Документация: [docs/behavior_scenarios.md](docs/behavior_scenarios.md) описывает поведение при первом старте, пропадании света, Reboot, потере сети и поведение мини-модуля. [docs/DECOMPOSITION.md](docs/DECOMPOSITION.md) содержит архитектуру, но частично ссылается на `main.cpp` в том виде, каким он был до разбиения на модули. Сверяйтесь с таблицей выше.

## Сборка

`pio` не добавлен в PATH, вызывать по полному пути:

```
~/.platformio/penv/Scripts/pio.exe run -e cyd                                  # сборка основного
~/.platformio/penv/Scripts/pio.exe run -e cyd_mini                             # сборка мини
~/.platformio/penv/Scripts/pio.exe run -e cyd -t upload --upload-port COMx     # прошивка основного
~/.platformio/penv/Scripts/pio.exe run -e cyd_mini -t upload --upload-port COMx  # прошивка мини
~/.platformio/penv/Scripts/pio.exe device monitor -p COM3 -b 115200 -f esp32_exception_decoder
```

- `default_envs = cyd`: команда без `-e` собирает только основной монитор. `src/mini/` в основной не входит, `main.cpp` и `ui.cpp` не входят в мини (`build_src_filter`).
- **Не перепутать платы.** Прошивать только с явными `-e` и `--upload-port`; перед прошивкой назвать пользователю env и порт. Если к USB подключены обе платы, а какая на каком порту, неизвестно, спросить. Первая строка serial-лога после загрузки — `FW_NAME` (`Deye_Mini: …` у мини).

Подробности в skill `pio-build-flash` (`.claude/skills/`).

## Инварианты (не ломать)

1. **Битый ответ не интерпретируется.** В `inverterHandleResponse()` кадр отбрасывается целиком (`dropFrame()`), соединение закрывается, старые значения на экране остаются, если: ответ короткий, нет `A5`, не сошлась контрольная сумма V5, не найден заголовок Modbus, данных меньше `REG_BLOCK_LEN*2`, не сошёлся Modbus CRC или значения неправдоподобны (`checkPlausibility()`: диапазоны плюс закон Ома для батареи). Значения сначала разбираются в `InverterSample` и применяются только после всех проверок. Новое поле добавлять туда же вместе с проверкой диапазона.
2. **`loop()` не блокировать.** Никаких длинных `delay()` и синхронных ожиданий. `lv_timer_handler()` вызывается каждый цикл. Ожидание ответа ограничено таймаутом `REQUEST_TIMEOUT_MS`. После таймаута обязательно вызывать `inverterStopClient()`, он сбрасывает `isRequestSent`, иначе опрос встанет.
3. **Опрос Modbus не идёт на вкладке Settings.** При включённом экране интервал `POLL_INTERVAL_MS` (5 с), при погашенном `SLEEP_POLL_INTERVAL_MS` (30 с), во сне запрашивается только основной блок (`inverterRequestData(true)`, без энергии генератора), чтобы `gridCheckState()` следил за наличием сети. При пробуждении (касание или BOOT) вызывается `inverterSetLastUpdate(0)`, чтобы частый опрос возобновился сразу. Мини всегда запрашивает только основной блок: раз в 15 с, при погашенном экране (ночью) раз в 30 с, до первого ответа раз в 5 с.
   **Логгер рассылает каждый ответ всем подключённым клиентам.** Основной монитор получает ответы на запросы мини, мини — на запросы основного (в том числе ответ про энергию генератора из одного регистра; мини его отбрасывает как `incomplete Modbus data`). Ответ не обязательно соответствует последнему своему запросу: длину и смысл кадра проверять, а не предполагать.
4. **Устройство может загрузиться раньше роутера** (сценарий после пропадания света). Wi‑Fi подключается с ретраями, затем идёт `ESP.restart()`. В работе потерю сети обрабатывает `networkCheckReconnect()`.
5. Настройки хранятся в NVS через модуль `settings`. Новая настройка добавляется по цепочке: дефолт в `config.h` → `settingsLoad`/`settingsSave*` → UI или поле WiFiManager.
6. Адреса регистров в `config.h` **десятичные** (как в документации Deye). Масштабы: напряжение батареи `/100`, ток батареи `/100` (signed), температура `(x-1000)/10`, сеть, PV и энергия `/10`, мощности без масштаба (батарея и сеть signed).
7. Время: `configTime(TZ*3600, DST ? 3600 : 0, …)`. DST — ручной флаг, не автоматический переход. Правки времени уже дважды ломали опрос Modbus, поэтому такие изменения делать отдельно и проверять изолированно.

## Порядок работы с пользователем

- Отвечать **по-русски**, комментарии в коде тоже по-русски (как в существующем коде).
- Для нетривиальных изменений сначала предложить план или сценарий, реализовывать после подтверждения («Примени»).
- Менять маленькими шагами: одно изменение, затем сборка. Пользователь часто просит откатить, поэтому смешанные правки не делать.
- Прошивку на железе проверяет **пользователь** и присылает serial-лог или фото экрана. Агент обязан убедиться, что проект **собирается** (`pio run -e cyd`; если затронуты общие модули или `src/mini/` — ещё и `pio run -e cyd_mini`). Прошивать и открывать монитор только по просьбе.
- Не коммитить без явной просьбы.
- Папка `build/` к проекту не относится (её создаёт расширение 1С), не трогать и не добавлять в git.
- Для документации библиотек (LVGL 8.3, TFT_eSPI, WiFiManager, ESP32 Arduino) использовать MCP **context7**.
