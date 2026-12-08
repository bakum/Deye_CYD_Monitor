#include "ui_settings.h"
#include "config.h"
#include "settings.h"
#include "display.h"
#include "network.h"
#include <lvgl.h>

// --- Callbacks ---
static void slider_event_cb(lv_event_t* e) {
    lv_obj_t* slider = lv_event_get_target(e);
    int val = (int)lv_slider_get_value(slider);
    settingsSetBrightness(val);
    backlightSet(settingsGetBrightness());
}

static void dropdown_timeout_event_cb(lv_event_t* e) {
    lv_obj_t* dropdown = lv_event_get_target(e);
    int selected = lv_dropdown_get_selected(dropdown);
    switch (selected) {
        case 0: SCREEN_TIMEOUT_MIN = 0; break;
        case 1: SCREEN_TIMEOUT_MIN = 1; break;
        case 2: SCREEN_TIMEOUT_MIN = 5; break;
        case 3: SCREEN_TIMEOUT_MIN = 10; break;
        case 4: SCREEN_TIMEOUT_MIN = 30; break;
    }
    settingsSaveScreenTimeout(SCREEN_TIMEOUT_MIN);
    settingsTouchReset();
}

static void dropdown_timezone_cb(lv_event_t* e) {
    lv_obj_t* dropdown = lv_event_get_target(e);
    int selected = lv_dropdown_get_selected(dropdown);
    TIMEZONE_HOUR = selected - 12;
    settingsSaveTimezone(TIMEZONE_HOUR);
    networkApplyTimeConfig();
    settingsTouchReset();
}

// Тихие часы: «с» (0 = Off, i = час i-1) и «до» (i = час i).
static lv_obj_t* dd_night_from = nullptr;
static lv_obj_t* dd_night_to = nullptr;

static void dropdown_night_cb(lv_event_t* e) {
    (void)e;
    int from = (int)lv_dropdown_get_selected(dd_night_from) - 1;
    int to = (int)lv_dropdown_get_selected(dd_night_to);
    // При Off выбор «до» не имеет смысла — список неактивен.
    if (from < 0) lv_obj_add_state(dd_night_to, LV_STATE_DISABLED);
    else lv_obj_clear_state(dd_night_to, LV_STATE_DISABLED);
    settingsSaveNightHours(from, to);
    settingsTouchReset();
}

static void btn_reboot_event_cb(lv_event_t* e) {
    (void)e;
    ESP.restart();
}

static void btn_reset_wifi_event_cb(lv_event_t* e) {
    (void)e;
    networkResetSettings();
    ESP.restart();
}

void uiBuildSettings(lv_obj_t* tab_settings, bool showTimeout) {
    // Settings: brightness
    lv_obj_t* label_bri = lv_label_create(tab_settings);
    lv_label_set_text(label_bri, "Brightness");
    lv_obj_align(label_bri, LV_ALIGN_TOP_LEFT, 5, 20);
    lv_obj_t* slider = lv_slider_create(tab_settings);
    lv_obj_set_width(slider, 160);
    lv_slider_set_value(slider, LCD_BRIGHTNESS, LV_ANIM_OFF);
    lv_obj_align(slider, LV_ALIGN_TOP_RIGHT, -10, 20);
    lv_obj_add_event_cb(slider, slider_event_cb, LV_EVENT_VALUE_CHANGED, NULL);

    // Строки ниже Timeout без неё поднимаются на её высоту, чтобы не было пустого места (мини-модуль).
    const lv_coord_t dy = showTimeout ? 0 : -40;

    // Settings: timeout (у мини-модуля строки нет)
    if (showTimeout) {
        lv_obj_t* label_to = lv_label_create(tab_settings);
        lv_label_set_text(label_to, "Timeout");
        lv_obj_align(label_to, LV_ALIGN_TOP_LEFT, 5, 65);
        lv_obj_t* dd_timeout = lv_dropdown_create(tab_settings);
        lv_dropdown_set_options(dd_timeout, "Always On\n1 min\n5 min\n10 min\n30 min");
        lv_obj_set_width(dd_timeout, 160);
        lv_obj_align(dd_timeout, LV_ALIGN_TOP_RIGHT, -10, 55);
        lv_obj_add_event_cb(dd_timeout, dropdown_timeout_event_cb, LV_EVENT_VALUE_CHANGED, NULL);
        int sel_idx = 3;
        if (SCREEN_TIMEOUT_MIN == 0) sel_idx = 0;
        else if (SCREEN_TIMEOUT_MIN == 1) sel_idx = 1;
        else if (SCREEN_TIMEOUT_MIN == 5) sel_idx = 2;
        else if (SCREEN_TIMEOUT_MIN == 10) sel_idx = 3;
        else if (SCREEN_TIMEOUT_MIN == 30) sel_idx = 4;
        lv_dropdown_set_selected(dd_timeout, sel_idx);
    }

    // Settings: timezone
    lv_obj_t* label_tz = lv_label_create(tab_settings);
    lv_label_set_text(label_tz, "Timezone");
    lv_obj_align(label_tz, LV_ALIGN_TOP_LEFT, 5, 105 + dy);
    lv_obj_t* dd_tz = lv_dropdown_create(tab_settings);
    lv_dropdown_set_options(dd_tz,
        "UTC-12\nUTC-11\nUTC-10\nUTC-9\nUTC-8\nUTC-7\nUTC-6\nUTC-5\nUTC-4\nUTC-3\nUTC-2\nUTC-1\n"
        "UTC\n"
        "UTC+1\nUTC+2\nUTC+3\nUTC+4\nUTC+5\nUTC+6\nUTC+7\nUTC+8\nUTC+9\nUTC+10\nUTC+11\nUTC+12\nUTC+13\nUTC+14");
    lv_obj_set_width(dd_tz, 160);
    lv_obj_align(dd_tz, LV_ALIGN_TOP_RIGHT, -10, 95 + dy);
    int tz_index = TIMEZONE_HOUR + 12;
    if (tz_index < 0) tz_index = 0;
    if (tz_index > 26) tz_index = 26;
    lv_dropdown_set_selected(dd_tz, tz_index);
    lv_obj_add_event_cb(dd_tz, dropdown_timezone_cb, LV_EVENT_VALUE_CHANGED, NULL);

    // Settings: тихие часы (тревога о сети не будит экран)
    lv_obj_t* label_night = lv_label_create(tab_settings);
    lv_label_set_text(label_night, "Night");
    lv_obj_align(label_night, LV_ALIGN_TOP_LEFT, 5, 145 + dy);
    static char hours_opts[24 * 3 + 1];       // "00\n01\n...\n23"
    static char from_opts[4 + 24 * 3 + 1];    // "Off\n00\n...\n23"
    hours_opts[0] = '\0';
    for (int h = 0; h < 24; h++) {
        char buf[4];
        snprintf(buf, sizeof(buf), h < 23 ? "%02d\n" : "%02d", h);
        strcat(hours_opts, buf);
    }
    snprintf(from_opts, sizeof(from_opts), "Off\n%s", hours_opts);
    dd_night_from = lv_dropdown_create(tab_settings);
    lv_dropdown_set_options(dd_night_from, from_opts);
    lv_obj_set_width(dd_night_from, 70);
    lv_obj_align(dd_night_from, LV_ALIGN_TOP_RIGHT, -100, 135 + dy);
    lv_dropdown_set_selected(dd_night_from, NIGHT_FROM_HOUR + 1);
    lv_obj_t* label_dash = lv_label_create(tab_settings);
    lv_label_set_text(label_dash, "-");
    lv_obj_align(label_dash, LV_ALIGN_TOP_RIGHT, -86, 145 + dy);
    dd_night_to = lv_dropdown_create(tab_settings);
    lv_dropdown_set_options(dd_night_to, hours_opts);
    lv_obj_set_width(dd_night_to, 70);
    lv_obj_align(dd_night_to, LV_ALIGN_TOP_RIGHT, -10, 135 + dy);
    lv_dropdown_set_selected(dd_night_to, NIGHT_TO_HOUR);
    if (NIGHT_FROM_HOUR < 0) lv_obj_add_state(dd_night_to, LV_STATE_DISABLED);
    lv_obj_add_event_cb(dd_night_from, dropdown_night_cb, LV_EVENT_VALUE_CHANGED, NULL);
    lv_obj_add_event_cb(dd_night_to, dropdown_night_cb, LV_EVENT_VALUE_CHANGED, NULL);

    // Reboot / Reset WiFi
    lv_obj_t* btn_reboot = lv_btn_create(tab_settings);
    lv_obj_set_size(btn_reboot, 100, 35);
    lv_obj_align(btn_reboot, LV_ALIGN_BOTTOM_LEFT, 10, 0);
    lv_obj_add_event_cb(btn_reboot, btn_reboot_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t* label_btn_r = lv_label_create(btn_reboot);
    lv_label_set_text(label_btn_r, "Reboot");
    lv_obj_center(label_btn_r);

    lv_obj_t* btn_reset = lv_btn_create(tab_settings);
    lv_obj_set_size(btn_reset, 100, 35);
    // Обе кнопки слева: правый нижний угол занят кнопкой возврата.
    lv_obj_align(btn_reset, LV_ALIGN_BOTTOM_LEFT, 120, 0);
    lv_obj_set_style_bg_color(btn_reset, lv_palette_main(LV_PALETTE_RED), 0);
    lv_obj_add_event_cb(btn_reset, btn_reset_wifi_event_cb, LV_EVENT_CLICKED, NULL);
    lv_obj_t* label_btn_w = lv_label_create(btn_reset);
    lv_label_set_text(label_btn_w, "Reset WiFi");
    lv_obj_center(label_btn_w);
}
