#ifndef UI_SETTINGS_H
#define UI_SETTINGS_H

#include <lvgl.h>

/**
 * Построить экран настроек (Brightness, Timeout, Timezone, Night, Reboot, Reset WiFi) на вкладке tab.
 * Общий для основного монитора и мини-модуля. showTimeout = false прячет строку Timeout:
 * мини-модуль горит всегда и гаснет только ночью.
 */
void uiBuildSettings(lv_obj_t* tab, bool showTimeout);

#endif
