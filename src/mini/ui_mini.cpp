/**
 * Мини-модуль: табло на одном экране — нагрузка, батарея, сеть.
 * Крупный шрифт, чтобы читалось издалека. Settings — скрытая вкладка, как у основного монитора.
 */
#include "ui_mini.h"
#include "ui_settings.h"
#include "config.h"
#include "inverter.h"
#include "batt_low.h"
#include "settings.h"  // INVERTER_POWER_W — порог «много из сети»
#include <lvgl.h>
#include <WiFi.h>
#include <time.h>

// Иконки вкладки Flow основного (src/flow_icons.c): 32×32, цвет через img_recolor.
LV_IMG_DECLARE(flow_icon_pv);
LV_IMG_DECLARE(flow_icon_grid);
LV_IMG_DECLARE(flow_icon_battery);
LV_IMG_DECLARE(flow_icon_home);
LV_IMG_DECLARE(flow_icon_gen);

/** Строка табло: иконка слева сверху, пояснение слева снизу, крупное значение справа. */
struct MiniRow {
    lv_obj_t* icon;
    lv_obj_t* sub;
    lv_obj_t* value;
    lv_align_t valueAlign;  // в ячейке значение прижато вниз, чтобы не наезжать на иконку
    lv_coord_t valueY;
};

static lv_obj_t* tabview;
static lv_obj_t* label_status;
static lv_obj_t* btn_settings;
static lv_obj_t* btn_back;
static MiniRow row_load;    // первая строка, левая треть: нагрузка
static MiniRow row_gridpw;  // первая строка, средняя треть: мощность сети
static MiniRow row_solar;   // первая строка, правая треть: мощность PV1 + PV2
static MiniRow row_batt;
static MiniRow row_grid;
static lv_obj_t* label_batt_temp;  // температура батареи справа от подписи BATTERY

// Температура батареи вне 5..45 °C — красным (как на вкладках Battery и Flow основного).
static const float BATT_TEMP_LOW_C = 5.0f;
static const float BATT_TEMP_HIGH_C = 45.0f;

// Раскладка 320×240: статус сверху (~24 px), под ним три строки с зазором 2 px.
// Первая строка разбита на три ячейки (LOAD | GRID | SOLAR), «kW» — в подписи. В треть (~100 px)
// число шрифтом 48 не влезает, поэтому там 36. Значение стоит под подписью, а не рядом,
// поэтому первая строка выше остальных.
static const lv_coord_t ROW_Y0 = 26;
static const lv_coord_t ROW1_H = 80;
static const lv_coord_t ROW_H = 64;
static const lv_coord_t ROW_GAP = 2;
static const lv_coord_t ROW_W = 312;
static const lv_coord_t CELL_GAP = 4;
static const lv_coord_t CELL_W = (ROW_W - 2 * CELL_GAP) / 3;  // 101

// Меньше — солнца нет, значение серое.
static const uint32_t SOLAR_IDLE_W = 10;
// Генератор показывается, только когда работает (как узел генератора на Flow основного).
static const int16_t GEN_IDLE_W = 30;
static lv_obj_t* gen_icon;   // в строке GRID между «ON» и напряжением
static lv_obj_t* gen_label;

// Мощность из сети и нагрузка выше «номинал инвертора − 1 kW» — красным (для 5 kW это 4 kW).
static const int32_t GRID_HIGH_MARGIN_W = 1000;

// Данные старше этого — значения серые, в статусе «no data».
static const uint32_t STALE_MS = 60000;
static bool staleShown = false;

// --- Тревога: весь экран красный, пока нет сети; после возврата — 2 мин зелёный ---
// Состояние сети меняется только по успешному ответу (uiMiniUpdate): таймаут и битый кадр
// не значат, что света нет.
enum GridState { GRID_UNKNOWN, GRID_ON, GRID_OFF };
enum AlarmMode { ALARM_NONE, ALARM_GRID_OFF, ALARM_GRID_RESTORED };
static GridState gridState = GRID_UNKNOWN;
static AlarmMode alarmMode = ALARM_NONE;
static uint32_t alarmStart = 0;      // millis() начала текущего режима тревоги
static uint32_t gridOffStart = 0;    // millis() пропадания света; 0 — неизвестно (света не было уже при старте)
static uint32_t gridOffDuration = 0; // сколько не было света, для экрана «GRID ON»
static char gridOffClock[6] = "";    // «14:32» — когда пропал свет; пусто, если время ещё не синхронизировано
static const uint32_t ALARM_BLINK_MS = 60000;            // первую минуту фон мигает
static const uint32_t ALARM_RESTORED_SHOW_MS = 2 * 60000; // «GRID ON» гаснет сам через 2 мин
static bool blinkLit = true;
// Низкий заряд без света (batt_low): строка BATT жёлтая (≤ 20 %), мигает (≤ 15 %); на каждом
// новом пороге панель «GRID OFF» снова мигает минуту. Красный текст на красной панели не виден.
static uint8_t battAlarmLevel = 0;  // уровень, на который экран уже отреагировал
static bool battTextLit = true;     // фаза мигания строки BATT

static lv_obj_t* alarm_panel;
static lv_obj_t* alarm_title;
static lv_obj_t* alarm_since;
static lv_obj_t* alarm_batt;
static lv_obj_t* alarm_load;
static lv_obj_t* alarm_gen;   // «GEN 2.40 kW», только когда генератор работает

static lv_color_t colorGrey() {
    return lv_palette_main(LV_PALETTE_GREY);
}

/** Генератор: фиолетовый, как на Flow основного (оранжевым уже показано солнце). */
static lv_color_t colorGen() {
    return lv_palette_main(LV_PALETTE_PURPLE);
}

static lv_color_t alarmColor() {
    return lv_palette_main(alarmMode == ALARM_GRID_RESTORED ? LV_PALETTE_GREEN : LV_PALETTE_RED);
}

/** «23 min» или «1h 23m». */
static String formatDuration(uint32_t ms) {
    uint32_t min = ms / 60000;
    if (min < 60) return String(min) + " min";
    return String(min / 60) + "h " + String(min % 60) + "m";
}

/** Строка или ячейка табло. unit — мелкая единица в правом верхнем углу («kW»), NULL — без неё. */
static MiniRow makeRow(lv_obj_t* parent, lv_coord_t x, lv_coord_t y, lv_coord_t w, lv_coord_t h,
                       const lv_img_dsc_t* icon, lv_color_t iconColor, const char* unit) {
    lv_obj_t* box = lv_obj_create(parent);
    lv_obj_set_size(box, w, h);
    lv_obj_set_pos(box, x, y);
    lv_obj_set_style_pad_all(box, 4, 0);
    lv_obj_set_scrollbar_mode(box, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(box, LV_OBJ_FLAG_CLICKABLE);

    MiniRow r;
    r.icon = lv_img_create(box);
    lv_img_set_src(r.icon, icon);
    lv_obj_set_style_img_recolor(r.icon, iconColor, 0);
    lv_obj_set_style_img_recolor_opa(r.icon, LV_OPA_COVER, 0);
    lv_obj_align(r.icon, LV_ALIGN_TOP_LEFT, 0, 0);

    if (unit) {
        lv_obj_t* u = lv_label_create(box);
        lv_obj_set_style_text_font(u, &lv_font_montserrat_16, 0);
        lv_obj_set_style_text_color(u, colorGrey(), 0);
        lv_label_set_text(u, unit);
        lv_obj_align(u, LV_ALIGN_TOP_RIGHT, -2, 2);
    }

    r.sub = lv_label_create(box);
    lv_obj_set_style_text_font(r.sub, &lv_font_montserrat_16, 0);
    lv_label_set_text(r.sub, "");
    lv_obj_align(r.sub, LV_ALIGN_BOTTOM_LEFT, 2, -2);

    // В ячейке (треть строки) значение шрифтом 36 под иконкой, прижато вниз: рядом с иконкой не помещается.
    bool cell = w < ROW_W;
    r.value = lv_label_create(box);
    lv_obj_set_style_text_font(r.value, cell ? &lv_font_montserrat_36 : &lv_font_montserrat_48, 0);
    lv_obj_set_style_text_color(r.value, colorGrey(), 0);
    lv_label_set_text(r.value, "--");
    r.valueAlign = cell ? LV_ALIGN_BOTTOM_RIGHT : LV_ALIGN_RIGHT_MID;
    r.valueY = cell ? 2 : 0;
    lv_obj_align(r.value, r.valueAlign, -2, r.valueY);
    return r;
}

/** Киловатты числом без единицы (она в подписи): «0.64», «4.01», «12.4», со знаком минус. */
static String formatKw(int32_t w) {
    float kw = w / 1000.0f;
    return String(kw, abs(w) < 10000 ? 2 : 1);
}

/** Мощность: до 1 kW — в ваттах, дальше в киловаттах. */
static String formatPower(uint32_t w) {
    if (w < 1000) return String(w) + " W";
    if (w < 10000) return String(w / 1000.0f, 2) + " kW";
    return String(w / 1000.0f, 1) + " kW";
}

/** Значение справа меняет ширину — выравнивание пересчитывается после смены текста. */
static void setValue(MiniRow& r, const String& text, lv_color_t color) {
    lv_label_set_text(r.value, text.c_str());
    lv_obj_set_style_text_color(r.value, color, 0);
    lv_obj_align(r.value, r.valueAlign, -2, r.valueY);
}

static void setSub(lv_obj_t* label, const String& text, lv_color_t color) {
    lv_label_set_text(label, text.c_str());
    lv_obj_set_style_text_color(label, color, 0);
}

static bool isStale() {
    uint32_t lastOk = inverterGetLastSuccessTimestamp();
    return lastOk != 0 && millis() - lastOk > STALE_MS;
}

/** Тексты на экране тревоги: длительность, батарея, нагрузка. Раз в секунду и после ответа. */
static void updateAlarmText() {
    if (alarmMode == ALARM_NONE) return;

    String since;
    if (isStale()) {
        // Старое состояние не выдаём за текущее.
        since = "no data " + formatDuration(millis() - inverterGetLastSuccessTimestamp());
    } else if (alarmMode == ALARM_GRID_OFF) {
        if (gridOffStart != 0) {
            String dur = formatDuration(millis() - gridOffStart);
            since = gridOffClock[0] ? String("since ") + gridOffClock + "  " + dur : dur;
        }
    } else if (gridOffDuration != 0) {
        since = "was off " + formatDuration(gridOffDuration);
    }
    lv_label_set_text(alarm_since, since.c_str());

    int16_t battPwr = inverterGetBattPower();
    String batt = "BATT " + String(inverterGetBattSOC()) + "%";
    if (battPwr < -10) batt += "  " LV_SYMBOL_CHARGE " " + formatPower(-battPwr);
    else if (battPwr > 10) batt += "  " LV_SYMBOL_DOWN " " + formatPower(battPwr);
    lv_label_set_text(alarm_batt, batt.c_str());
    lv_obj_set_style_text_color(alarm_batt,
                                battLowGetLevel() > 0 ? lv_palette_main(LV_PALETTE_YELLOW) : lv_color_white(), 0);

    uint16_t homePwr = inverterGetHomePower();
    uint32_t loadTotal = (uint32_t)inverterGetLoadPower() + (homePwr > 20 ? homePwr : 0);
    lv_label_set_text(alarm_load, ("LOAD " + formatPower(loadTotal)).c_str());

    int16_t genPwr = inverterGetGenPower();
    lv_label_set_text(alarm_gen, genPwr > GEN_IDLE_W ? ("GEN " + formatPower(genPwr)).c_str() : "");
}

/** Включить экран тревоги на всё табло. Подсветку (100 %, если экран не погашен ночью) выставляет main_mini. */
static void alarmStartMode(AlarmMode mode) {
    alarmMode = mode;
    alarmStart = millis();
    blinkLit = true;
    lv_label_set_text(alarm_title, mode == ALARM_GRID_OFF ? "GRID OFF" : "GRID ON");
    lv_obj_set_style_bg_color(alarm_panel, alarmColor(), 0);
    lv_obj_clear_flag(alarm_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_set_style_text_color(label_status, lv_color_white(), 0);
    updateAlarmText();
    Serial.printf("[%lu] Alarm: %s\n", (unsigned long)millis(), mode == ALARM_GRID_OFF ? "grid OFF" : "grid restored");
}

static void alarmStop() {
    alarmMode = ALARM_NONE;
    lv_obj_add_flag(alarm_panel, LV_OBJ_FLAG_HIDDEN);
    lv_obj_remove_local_style_prop(label_status, LV_STYLE_TEXT_COLOR, 0);  // обратно цвет темы
    Serial.printf("[%lu] Alarm: done\n", (unsigned long)millis());
}

/** Сеть по новому успешному ответу: смена состояния включает/переключает тревогу. */
static void gridCheckState(float gridV) {
    GridState now = gridV < GRID_OFF_VOLTS ? GRID_OFF : GRID_ON;
    if (now == gridState) return;

    if (now == GRID_OFF) {
        // При старте без света время пропадания неизвестно — показываем только «GRID OFF».
        gridOffStart = (gridState == GRID_UNKNOWN) ? 0 : millis();
        gridOffClock[0] = '\0';
        struct tm t;
        if (gridOffStart != 0 && getLocalTime(&t, 0))
            snprintf(gridOffClock, sizeof(gridOffClock), "%02d:%02d", t.tm_hour, t.tm_min);
        Serial.printf("[%lu] Grid: %s (%.1fV)\n", (unsigned long)millis(),
                      gridState == GRID_UNKNOWN ? "OFF at start" : "LOST", gridV);
        alarmStartMode(ALARM_GRID_OFF);
    } else if (gridState == GRID_OFF) {
        gridOffDuration = gridOffStart != 0 ? millis() - gridOffStart : 0;
        Serial.printf("[%lu] Grid: RESTORED (%.1fV)\n", (unsigned long)millis(), gridV);
        alarmStartMode(ALARM_GRID_RESTORED);
    } else {
        Serial.printf("[%lu] Grid: ON at start (%.1fV)\n", (unsigned long)millis(), gridV);
    }
    gridState = now;
}

/** Низкий заряд: новый порог — панель снова мигает минуту; ≤ 15 % — мигает строка BATT. */
static void battAlarmTick() {
    uint8_t lvl = battLowGetLevel();
    if (lvl != battAlarmLevel) {
        bool rising = lvl > battAlarmLevel;
        battAlarmLevel = lvl;
        updateAlarmText();  // цвет строки BATT
        if (rising && alarmMode == ALARM_GRID_OFF) {
            alarmStart = millis();
            blinkLit = true;
            lv_obj_set_style_bg_color(alarm_panel, alarmColor(), 0);
            Serial.printf("[%lu] Alarm: batt %d%%, blink again\n", (unsigned long)millis(),
                          lvl == 2 ? BATT_LOW_CRIT_SOC : BATT_LOW_WARN_SOC);
        }
    }
    bool lit = battAlarmLevel < 2 || !battTextLit;  // тик раз в 500 мс — переключаем фазу каждый тик
    if (lit != battTextLit) {
        battTextLit = lit;
        lv_obj_set_style_text_opa(alarm_batt, lit ? LV_OPA_COVER : LV_OPA_TRANSP, 0);
    }
}

/** Мигание первую минуту «нет сети» и автоснятие «GRID ON». Таймер LVGL 500 мс, без delay(). */
static void alarmTick() {
    battAlarmTick();
    if (alarmMode == ALARM_GRID_OFF) {
        uint32_t elapsed = millis() - alarmStart;
        bool lit = elapsed >= ALARM_BLINK_MS || (elapsed / 500) % 2 == 0;
        if (lit != blinkLit) {
            blinkLit = lit;
            lv_obj_set_style_bg_color(alarm_panel, lit ? alarmColor() : lv_color_black(), 0);
        }
    } else if (alarmMode == ALARM_GRID_RESTORED && millis() - alarmStart > ALARM_RESTORED_SHOW_MS) {
        alarmStop();
    }
}

/** Данные устарели — значения табло серые, пока не придёт свежий ответ (uiMiniUpdate). */
static void applyStale() {
    if (staleShown || !isStale()) return;
    staleShown = true;
    MiniRow* rows[] = {&row_load, &row_gridpw, &row_solar, &row_batt, &row_grid};
    for (MiniRow* r : rows) {
        lv_obj_set_style_text_color(r->value, colorGrey(), 0);
        lv_obj_set_style_text_color(r->sub, colorGrey(), 0);
    }
    lv_obj_set_style_text_color(label_batt_temp, colorGrey(), 0);
    lv_obj_set_style_text_color(gen_label, colorGrey(), 0);
    lv_obj_set_style_img_recolor(gen_icon, colorGrey(), 0);
}

// Строка статуса от x=5 до шестерёнки (x≈294) с запасом.
static const lv_coord_t STATUS_TEXT_MAX_W = 280;

/** Ширина строки статуса в px (команды recolor не считаются). */
static lv_coord_t statusTextWidth(const String& s) {
    return lv_txt_get_width(s.c_str(), s.length(), &lv_font_montserrat_14, 0, LV_TEXT_FLAG_RECOLOR);
}

/**
 * SSID, укороченный до «..», чтобы head + SSID + tail влезли в STATUS_TEXT_MAX_W (как у основного).
 * «#» экранируется после обрезки, чтобы не разрезать пару «##». Символа «…» в шрифте нет.
 */
static String statusFitSsid(const String& head, String ssid, const String& tail) {
    bool cut = false;
    while (ssid.length() > 0) {
        String s = ssid;
        s.replace("#", "##");  // «#» в recolor — команда цвета, «##» — сам символ
        if (cut) s += "..";
        if (statusTextWidth(head + s + tail) <= STATUS_TEXT_MAX_W) return s;
        // Убрать последний символ UTF-8 целиком.
        int n = ssid.length() - 1;
        while (n > 0 && ((uint8_t)ssid[n] & 0xC0) == 0x80) n--;
        ssid.remove(n);
        cut = true;
    }
    return "..";
}

/** Строка статуса: время, Wi‑Fi (значок и SSID), свежесть данных инвертора. Таймер LVGL раз в секунду. */
static void updateStatusBar() {
    char timeStr[8] = "--:--";
    struct tm t;
    if (getLocalTime(&t, 0)) snprintf(timeStr, sizeof(timeStr), "%02d:%02d", t.tm_hour, t.tm_min);

    // Значок Wi‑Fi по уровню сигнала, как у основного: зелёный > -60 dBm, оранжевый до -75, иначе красный.
    lv_color_t wifiColor = lv_palette_main(LV_PALETTE_RED);
    String ssid = "No WiFi";
    if (WiFi.status() == WL_CONNECTED) {
        int rssi = WiFi.RSSI();
        if (rssi > -60) wifiColor = lv_palette_main(LV_PALETTE_GREEN);
        else if (rssi > -75) wifiColor = lv_palette_main(LV_PALETTE_ORANGE);
        ssid = WiFi.SSID();
    }

    String inv;
    uint32_t lastOk = inverterGetLastSuccessTimestamp();
    if (lastOk == 0) {
        inv = "waiting data";
    } else {
        uint32_t ageS = (millis() - lastOk) / 1000;
        if (ageS < 60) inv = String(ageS) + " s ago";
        // На красном экране тревоги красный текст не виден — там «no data» жёлтым.
        else inv = String(alarmMode == ALARM_NONE ? "#F44336" : "#FFEB3B") + " no data " + String(ageS / 60) + " min#";
    }

    // «11:11   📶 Home   7 s ago»: длинный SSID укорачивается, время и свежесть данных видны всегда.
    char icon[24];
    snprintf(icon, sizeof(icon), "#%06lX %s#", (unsigned long)(lv_color_to32(wifiColor) & 0xFFFFFF), LV_SYMBOL_WIFI);
    String head = String(timeStr) + "   " + icon + " ";
    String tail = "   " + inv;
    String status = head + statusFitSsid(head, ssid, tail) + tail;
    lv_label_set_text(label_status, status.c_str());

    applyStale();
    updateAlarmText();
}

void uiMiniUpdate() {
    staleShown = false;  // свежий ответ: цвета значений ниже выставляются заново

    // Нагрузка — как узел «дом» на Flow основного: выход инвертора плюс нагрузка до инвертора по CT.
    uint16_t loadPwr = inverterGetLoadPower();
    uint16_t homePwr = inverterGetHomePower();
    uint32_t loadTotal = (uint32_t)loadPwr + (homePwr > 20 ? homePwr : 0);
    // Как мощность сети ниже: выше «номинал − 1 kW» — красным, инвертор близок к пределу.
    lv_color_t loadColor = lv_palette_main(LV_PALETTE_BLUE);
    if ((int32_t)loadTotal > (int32_t)INVERTER_POWER_W - GRID_HIGH_MARGIN_W) loadColor = lv_palette_main(LV_PALETTE_RED);
    setValue(row_load, formatKw(loadTotal), loadColor);

    // Мощность сети — как на Flow основного (сетевой вход инвертора), > 0 — потребление из сети.
    // Выше «номинал − 1 kW» — красным, отдача в сеть — зелёным.
    int16_t gridPwr = inverterGetGridPower();
    lv_color_t gridPwrColor = lv_palette_darken(LV_PALETTE_GREY, 4);
    if (gridPwr > (int32_t)INVERTER_POWER_W - GRID_HIGH_MARGIN_W) gridPwrColor = lv_palette_main(LV_PALETTE_RED);
    else if (gridPwr < -10) gridPwrColor = lv_palette_main(LV_PALETTE_GREEN);
    setValue(row_gridpw, formatKw(gridPwr), gridPwrColor);

    // Солнце: PV1 + PV2, как на вкладке Solar основного. Нет солнца — серым.
    uint32_t pvTotal = inverterGetPvTotalPower();
    setValue(row_solar, formatKw(pvTotal),
             pvTotal >= SOLAR_IDLE_W ? lv_palette_main(LV_PALETTE_ORANGE) : colorGrey());

    // Батарея: SOC цветом как дуга на вкладке Battery; мощность < 0 — заряд.
    uint16_t soc = inverterGetBattSOC();
    lv_color_t socColor = lv_palette_main(LV_PALETTE_GREEN);
    if (soc < 20) socColor = lv_palette_main(LV_PALETTE_RED);
    else if (soc < 50) socColor = lv_palette_main(LV_PALETTE_ORANGE);
    setValue(row_batt, String(soc) + "%", socColor);

    float temp = inverterGetBattTemp();
    bool tempBad = temp < BATT_TEMP_LOW_C || temp > BATT_TEMP_HIGH_C;
    setSub(label_batt_temp, String(temp, 1) + " °C",
           tempBad ? lv_palette_main(LV_PALETTE_RED) : lv_palette_darken(LV_PALETTE_GREY, 4));

    int16_t battPwr = inverterGetBattPower();
    if (battPwr < -10)
        setSub(row_batt.sub, String(LV_SYMBOL_CHARGE " ") + formatPower(-battPwr), lv_palette_main(LV_PALETTE_GREEN));
    else if (battPwr > 10)
        setSub(row_batt.sub, String(LV_SYMBOL_DOWN " ") + formatPower(battPwr), lv_palette_main(LV_PALETTE_ORANGE));
    else
        setSub(row_batt.sub, "idle", colorGrey());

    // Сеть: напряжение; ниже GRID_OFF_VOLTS — внешней сети нет.
    float gridV = inverterGetGridVolts();
    bool gridOn = gridV >= GRID_OFF_VOLTS;
    lv_color_t gridColor = lv_palette_main(gridOn ? LV_PALETTE_GREEN : LV_PALETTE_RED);
    setValue(row_grid, String((int)(gridV + 0.5f)) + " V", gridColor);
    setSub(row_grid.sub, gridOn ? "ON" : "OFF", gridColor);

    // Генератор: в строке GRID слева от напряжения, только когда работает.
    int16_t genPwr = inverterGetGenPower();
    if (genPwr > GEN_IDLE_W) {
        setSub(gen_label, formatPower(genPwr), colorGen());
        lv_obj_set_style_img_recolor(gen_icon, colorGen(), 0);
        // Ширина напряжения и мощности меняется — выравнивание пересчитывается каждый раз.
        lv_obj_align_to(gen_label, row_grid.value, LV_ALIGN_OUT_LEFT_MID, -14, 0);
        lv_obj_align_to(gen_icon, gen_label, LV_ALIGN_OUT_LEFT_MID, -4, 0);
        lv_obj_clear_flag(gen_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(gen_icon, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_add_flag(gen_label, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(gen_icon, LV_OBJ_FLAG_HIDDEN);
    }

    gridCheckState(gridV);
    updateAlarmText();
}

void uiMiniSetStatusText(const char* text) {
    lv_label_set_text(label_status, text);
}

void uiMiniSetTab(UiMiniTab tab) {
    lv_tabview_set_act(tabview, tab, LV_ANIM_OFF);
    if (tab == MINI_TAB_SETTINGS) {
        lv_obj_add_flag(btn_settings, LV_OBJ_FLAG_HIDDEN);
        lv_obj_clear_flag(btn_back, LV_OBJ_FLAG_HIDDEN);
    } else {
        lv_obj_clear_flag(btn_settings, LV_OBJ_FLAG_HIDDEN);
        lv_obj_add_flag(btn_back, LV_OBJ_FLAG_HIDDEN);
    }
}

bool uiMiniAlarmActive() {
    return alarmMode != ALARM_NONE;
}

bool uiMiniIsSettings() {
    return lv_tabview_get_tab_act(tabview) == MINI_TAB_SETTINGS;
}

void uiMiniBuild() {
    tabview = lv_tabview_create(lv_scr_act(), LV_DIR_BOTTOM, 40);
    lv_obj_add_flag(lv_tabview_get_tab_btns(tabview), LV_OBJ_FLAG_HIDDEN);
    // Свайп выключен: вкладок две, случайное движение пальцем не должно открывать настройки.
    lv_obj_clear_flag(lv_tabview_get_content(tabview), LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t* tab_main = lv_tabview_add_tab(tabview, "Main");
    lv_obj_t* tab_settings = lv_tabview_add_tab(tabview, "Settings");

    lv_obj_set_style_pad_all(tab_main, 0, 0);
    lv_obj_clear_flag(tab_main, LV_OBJ_FLAG_SCROLLABLE);
    // Иконки как на Flow основного: солнце оранжевое, остальные тёмно-серые.
    const lv_color_t iconDark = lv_palette_darken(LV_PALETTE_GREY, 4);
    row_load = makeRow(tab_main, 4, ROW_Y0, CELL_W, ROW1_H, &flow_icon_home, iconDark, "kW");
    row_gridpw = makeRow(tab_main, 4 + CELL_W + CELL_GAP, ROW_Y0, CELL_W, ROW1_H, &flow_icon_grid, iconDark, "kW");
    row_solar = makeRow(tab_main, 4 + 2 * (CELL_W + CELL_GAP), ROW_Y0, CELL_W, ROW1_H, &flow_icon_pv,
                        lv_palette_main(LV_PALETTE_ORANGE), "kW");
    const lv_coord_t row2Y = ROW_Y0 + ROW1_H + ROW_GAP;
    row_batt = makeRow(tab_main, 4, row2Y, ROW_W, ROW_H, &flow_icon_battery, iconDark, NULL);
    row_grid = makeRow(tab_main, 4, row2Y + ROW_H + ROW_GAP, ROW_W, ROW_H, &flow_icon_grid, iconDark, NULL);

    label_batt_temp = lv_label_create(lv_obj_get_parent(row_batt.icon));
    lv_obj_set_style_text_font(label_batt_temp, &lv_font_montserrat_16, 0);
    lv_obj_set_style_text_color(label_batt_temp, colorGrey(), 0);
    lv_label_set_text(label_batt_temp, "-- °C");
    lv_obj_align_to(label_batt_temp, row_batt.icon, LV_ALIGN_OUT_RIGHT_MID, 10, 0);

    lv_obj_t* gridBox = lv_obj_get_parent(row_grid.icon);
    gen_icon = lv_img_create(gridBox);
    lv_img_set_src(gen_icon, &flow_icon_gen);
    lv_obj_set_style_img_recolor_opa(gen_icon, LV_OPA_COVER, 0);
    lv_obj_add_flag(gen_icon, LV_OBJ_FLAG_HIDDEN);
    gen_label = lv_label_create(gridBox);
    lv_obj_set_style_text_font(gen_label, &lv_font_montserrat_22, 0);
    lv_label_set_text(gen_label, "");
    lv_obj_add_flag(gen_label, LV_OBJ_FLAG_HIDDEN);

    // Экран тревоги поверх строк табло, на всю вкладку. Статус и шестерёнка в top layer остаются сверху.
    alarm_panel = lv_obj_create(tab_main);
    lv_obj_set_size(alarm_panel, LV_PCT(100), LV_PCT(100));
    lv_obj_set_pos(alarm_panel, 0, 0);
    lv_obj_set_style_radius(alarm_panel, 0, 0);
    lv_obj_set_style_border_width(alarm_panel, 0, 0);
    lv_obj_set_style_bg_opa(alarm_panel, LV_OPA_COVER, 0);
    lv_obj_set_style_text_color(alarm_panel, lv_color_white(), 0);
    lv_obj_set_scrollbar_mode(alarm_panel, LV_SCROLLBAR_MODE_OFF);
    lv_obj_clear_flag(alarm_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_clear_flag(alarm_panel, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_flag(alarm_panel, LV_OBJ_FLAG_HIDDEN);

    alarm_title = lv_label_create(alarm_panel);
    lv_obj_set_style_text_font(alarm_title, &lv_font_montserrat_48, 0);
    lv_label_set_text(alarm_title, "GRID OFF");
    lv_obj_align(alarm_title, LV_ALIGN_CENTER, 0, -60);

    alarm_since = lv_label_create(alarm_panel);
    alarm_batt = lv_label_create(alarm_panel);
    alarm_load = lv_label_create(alarm_panel);
    alarm_gen = lv_label_create(alarm_panel);
    lv_obj_t* lines[] = {alarm_since, alarm_batt, alarm_load, alarm_gen};
    for (int i = 0; i < 4; i++) {
        lv_obj_set_style_text_font(lines[i], &lv_font_montserrat_22, 0);
        lv_obj_set_width(lines[i], LV_PCT(100));
        lv_obj_set_style_text_align(lines[i], LV_TEXT_ALIGN_CENTER, 0);
        lv_label_set_text(lines[i], "");
        lv_obj_align(lines[i], LV_ALIGN_CENTER, 0, -15 + i * 32);
    }
    lv_timer_create([](lv_timer_t* t) { alarmTick(); }, 500, NULL);

    uiBuildSettings(tab_settings, false);

    // Top layer: статус слева, шестерёнка справа, кнопка возврата — только на Settings.
    lv_obj_t* top_layer = lv_layer_top();
    label_status = lv_label_create(top_layer);
    lv_obj_set_style_text_font(label_status, &lv_font_montserrat_14, 0);
    lv_label_set_recolor(label_status, true);
    lv_label_set_text(label_status, "Init...");
    lv_obj_align(label_status, LV_ALIGN_TOP_LEFT, 5, 5);

    btn_settings = lv_label_create(top_layer);
    lv_obj_set_size(btn_settings, 24, 24);
    lv_obj_align(btn_settings, LV_ALIGN_TOP_RIGHT, -2, 2);
    lv_obj_set_style_text_align(btn_settings, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_font(btn_settings, &lv_font_montserrat_18, 0);
    lv_obj_set_style_text_color(btn_settings, colorGrey(), 0);
    lv_obj_set_style_text_color(btn_settings, lv_palette_darken(LV_PALETTE_GREY, 3), LV_STATE_PRESSED);
    lv_label_set_text(btn_settings, LV_SYMBOL_SETTINGS);
    lv_obj_set_ext_click_area(btn_settings, 8);
    lv_obj_add_flag(btn_settings, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_add_event_cb(btn_settings, [](lv_event_t* e) { uiMiniSetTab(MINI_TAB_SETTINGS); }, LV_EVENT_CLICKED, NULL);

    btn_back = lv_btn_create(top_layer);
    lv_obj_set_size(btn_back, 40, 40);
    lv_obj_set_style_radius(btn_back, LV_RADIUS_CIRCLE, 0);
    lv_obj_align(btn_back, LV_ALIGN_BOTTOM_RIGHT, -6, -6);
    lv_obj_add_event_cb(btn_back, [](lv_event_t* e) { uiMiniSetTab(MINI_TAB_MAIN); }, LV_EVENT_CLICKED, NULL);
    lv_obj_t* label_back = lv_label_create(btn_back);
    lv_label_set_text(label_back, LV_SYMBOL_LEFT);
    lv_obj_center(label_back);

    // Статус-строку переписывает network до подключения; таймер запускается из main_mini после WiFi.
    uiMiniSetTab(MINI_TAB_MAIN);
}

/** Запустить ежесекундное обновление строки статуса (после подключения Wi‑Fi). */
void uiMiniStartStatusTimer() {
    lv_timer_create([](lv_timer_t* t) { updateStatusBar(); }, 1000, NULL);
}
