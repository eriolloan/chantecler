/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2008 by Jonathan Gordon
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY OF ANY
 * KIND, either express or implied.
 *
 ****************************************************************************/

#include <stdio.h>
#include "config.h"
#include "action.h"
#include "audio.h"
#include "font.h"
#include "icons.h"
#include "lang.h"
#include "misc.h"
#include "talk.h"
#include "option_select.h"
#include "panel.h"
#include "powermgmt.h"
#include "quickscreen.h"
#include "settings.h"
#include "settings_list.h"
#include "viewport.h"
#if CONFIG_RTC
#include "timefuncs.h"
#endif

#define QS_MARGIN   10  /* outer margin */
#define QS_GAP       8  /* gap between blocks */
#define QS_PAD       6  /* padding inside gauges and cards */

/* the wheel edits one of the two gauges; select switches; remembered
 * across invocations */
static const struct settings_list *qs_gauges[2];
static int qs_active;

/* kept for the skin engine; custom skinned quickscreens are gone */
void quickscreen_set_skinned(enum screen_type screen, bool skinned)
{
    (void)screen;
    (void)skinned;
}

/* label line with the value right-aligned, bar underneath; the active
 * gauge gets a frame */
static void qs_draw_gauge(struct screen *display, struct viewport *vp,
                          int y, int h, const struct settings_list *setting,
                          bool active)
{
    char buf[32];
    int count, val, tw, th;
    int lh = display->getcharheight();
    const char *value = option_get_valuestring(setting, buf, sizeof(buf),
                                               option_value_as_int(setting));

    display->putsxy(QS_MARGIN + QS_PAD, y + QS_PAD,
                    P2STR(ID2P(setting->lang_id)));
    display->getstringsize(value, &tw, &th);
    display->putsxy(vp->width - QS_MARGIN - QS_PAD - tw, y + QS_PAD, value);

    int bx = QS_MARGIN + QS_PAD;
    int bw = vp->width - 2 * (QS_MARGIN + QS_PAD);
    int by = y + QS_PAD + lh + 4;
    int bh = y + h - QS_PAD - by;
    display->drawrect(bx, by, bw, bh);
    if (get_setting_info_for_bar(setting, 0, &count, &val) && count > 1)
        display->fillrect(bx, by, 2 + (bw - 2) * val / (count - 1), bh);

    if (active)
    {
        display->drawrect(QS_MARGIN, y, vp->width - 2 * QS_MARGIN, h);
        display->drawrect(QS_MARGIN + 1, y + 1,
                          vp->width - 2 * QS_MARGIN - 2, h - 2);
    }
}

/* bordered card: button arrow, title, current value */
static void qs_draw_card(struct screen *display, int x, int y, int w, int h,
                         enum icons_7x8 icon, const char *title,
                         const char *value)
{
    int lh = display->getcharheight();
    display->drawrect(x, y, w, h);
    display->mono_bitmap(bitmap_icons_7x8[icon],
                         x + QS_PAD, y + QS_PAD + (lh - 8) / 2, 7, 8);
    display->putsxy(x + QS_PAD + 7 + 6, y + QS_PAD, title);
    display->putsxy(x + QS_PAD + 7 + 6, y + QS_PAD + lh + 2, value);
}

static void qs_draw(void)
{
    char buf[32];
    int tw, th;

    FOR_NB_SCREENS(i)
    {
        struct screen *display = &screens[i];
        struct viewport vp = {0};
        viewport_set_fullscreen(&vp, i);
        struct viewport *last_vp = display->set_viewport(&vp);
        display->clear_viewport();
        int lh = display->getcharheight();

        /* header: time left, battery right */
#if CONFIG_RTC
        struct tm *now = get_time();
        if (now)
        {
            snprintf(buf, sizeof(buf), "%02d:%02d", now->tm_hour, now->tm_min);
            display->putsxy(QS_MARGIN, QS_MARGIN, buf);
        }
#endif
        int level = battery_level();
        if (level >= 0)
        {
            snprintf(buf, sizeof(buf), "%d%%", level);
            display->getstringsize(buf, &tw, &th);
            display->putsxy(vp.width - QS_MARGIN - tw, QS_MARGIN, buf);
        }

        /* the two gauges */
        int gh = 2 * lh + 2 * QS_PAD;
        int gy = QS_MARGIN + lh + QS_GAP;
        qs_draw_gauge(display, &vp, gy, gh, qs_gauges[0], qs_active == 0);
        qs_draw_gauge(display, &vp, gy + gh + QS_GAP, gh, qs_gauges[1],
                      qs_active == 1);

        /* 2x2 cards for the buttons */
        int cy = gy + 2 * (gh + QS_GAP);
        int cw = (vp.width - 2 * QS_MARGIN - QS_GAP) / 2;
        int ch = (vp.height - cy - QS_MARGIN - QS_GAP) / 2;

        qs_draw_card(display, QS_MARGIN, cy, cw, ch, Icon_FastBackward,
                     str(LANG_SHUFFLE),
                     str(global_settings.playlist_shuffle ?
                         LANG_SET_BOOL_YES : LANG_SET_BOOL_NO));

        const struct settings_list *repeat =
            find_setting(&global_settings.repeat_mode);
        qs_draw_card(display, QS_MARGIN + cw + QS_GAP, cy, cw, ch,
                     Icon_FastForward, str(LANG_REPEAT),
                     option_get_valuestring(repeat, buf, sizeof(buf),
                                            global_settings.repeat_mode));

        int sleep_left = get_sleep_timer();
        if (sleep_left)
            snprintf(buf, sizeof(buf), "%d %s", (sleep_left + 59) / 60,
                     unit_strings_core[UNIT_MIN]);
        else
            snprintf(buf, sizeof(buf), "%s", str(LANG_OFF));
        qs_draw_card(display, QS_MARGIN, cy + ch + QS_GAP, cw, ch,
                     Icon_DownArrow, str(LANG_SLEEP_TIMER), buf);

        /* "Menu" names the physical button, it is not translated */
        qs_draw_card(display, QS_MARGIN + cw + QS_GAP, cy + ch + QS_GAP,
                     cw, ch, Icon_UpArrow, "Menu", str(LANG_CLOSE));

        display->update_viewport();
        display->set_viewport(last_vp);
    }
}

static void qs_cleanup(void *parameter)
{
    (void)parameter;
    FOR_NB_SCREENS(i)
        viewportmanager_theme_undo(i, false);
    pop_current_activity();
}

int quickscreen_show(int button_enter)
{
    bool changed = false;
    const struct settings_list *shuffle =
        find_setting(&global_settings.playlist_shuffle);
    const struct settings_list *repeat =
        find_setting(&global_settings.repeat_mode);

    qs_gauges[0] = find_setting(&global_status.volume);
    qs_gauges[1] = find_setting(&global_settings.brightness);

    push_current_activity(ACTIVITY_QUICKSCREEN);
    FOR_NB_SCREENS(i)
    {
        screens[i].set_viewport(NULL);
        screens[i].scroll_stop();
        viewportmanager_theme_enable(i, false, NULL);
    }
    qs_draw();

    while (1)
    {
        /* finite timeout keeps the clock, battery and sleep countdown
         * fresh */
        int button = get_action(CONTEXT_QUICKSCREEN, HZ);
        bool done = false;

        if (default_event_handler_ex(button, qs_cleanup, NULL)
            == SYS_USB_CONNECTED)
        {
            if (changed)
                settings_save();
            return QUICKSCREEN_IN_USB;
        }

        switch (button)
        {
            case ACTION_QS_VOLUP:
            case ACTION_QS_VOLDOWN:
                panel_step_setting(qs_gauges[qs_active],
                                   button == ACTION_QS_VOLUP ? 1 : -1);
                changed = true;
                break;

            case ACTION_STD_OK: /* select: switch the wheel's gauge */
                qs_active ^= 1;
                break;

            case ACTION_QS_LEFT: /* shuffle on/off */
                option_select_next_val(shuffle, false, true);
                changed = true;
                break;

            case ACTION_QS_RIGHT: /* repeat off/all/one */
            {
                int mode = global_settings.repeat_mode;
                mode = (mode == REPEAT_OFF) ? REPEAT_ALL :
                       (mode == REPEAT_ALL) ? REPEAT_ONE : REPEAT_OFF;
                global_settings.repeat_mode = mode;
                if (repeat->choice_setting->option_callback)
                    repeat->choice_setting->option_callback(mode);
                changed = true;
                break;
            }

            case ACTION_QS_DOWN: /* sleep timer off/15/30/60 */
            {
                int left = get_sleep_timer();
                set_sleeptimer_duration(!left ? 15 :
                                        (left <= 15 * 60) ? 30 :
                                        (left <= 30 * 60) ? 60 : 0);
                break;
            }

            case ACTION_QS_TOP: /* menu: leave */
            case ACTION_STD_CANCEL:
                done = true;
                break;

            default:
                if (button == button_enter)
                    done = true;
                break;
        }
        if (done)
            break;

        qs_draw();
    }

    qs_cleanup(NULL);
    if (changed)
        settings_save();
    return QUICKSCREEN_OK;
}
