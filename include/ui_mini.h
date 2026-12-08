#ifndef UI_MINI_H
#define UI_MINI_H

#include <lvgl.h>

/** Вкладки мини-модуля. Таббар скрыт; Settings открывается шестерёнкой или долгим BOOT. */
enum UiMiniTab {
    MINI_TAB_MAIN = 0,
    MINI_TAB_SETTINGS = 1
};

/** Построить табло и скрытую вкладку Settings. Вызвать после lvglInit и settingsLoad. */
void uiMiniBuild();

/** Обновить табло данными инвертора (колбэк inverter после успешного ответа). */
void uiMiniUpdate();

/** Текст в строке статуса (для network при подключении и ретраях). */
void uiMiniSetStatusText(const char* text);

/** Запустить ежесекундное обновление строки статуса. Вызвать после подключения Wi‑Fi,
 *  чтобы до этого в строке оставались сообщения network (точка доступа, ретраи). */
void uiMiniStartStatusTimer();

/** Переключить вкладку и показать/спрятать шестерёнку и кнопку возврата. */
void uiMiniSetTab(UiMiniTab tab);

/** Идёт тревога («GRID OFF» или 2 мин «GRID ON») — подсветка на 100 %, если экран не погашен. */
bool uiMiniAlarmActive();

/** Открыта вкладка Settings — опрос не идёт. */
bool uiMiniIsSettings();

#endif
