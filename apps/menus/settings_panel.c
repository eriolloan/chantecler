/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * The fork's flat Settings screen: one panel, five groups, the full
 * legacy tree behind "Advanced" until its remains are purged.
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

#include "config.h"
#include "lang.h"
#include "menu.h"
#include "settings.h"
#include "panel.h"
#include "exported_menus.h"
#include "option_select.h"

extern const struct menu_item_ex main_menu_; /* legacy settings tree */
int time_screen(void *ignored);              /* time_menu.c */
int rockbox_info_screen(void);               /* main_menu.c */

static int go_equalizer(void)
{
    return do_menu(&equalizer_menu, NULL, NULL, false);
}

static int go_volume_limit(void)
{
    option_screen(find_setting(&global_settings.volume_limit),
                  NULL, false, ID2P(LANG_VOLUME_LIMIT));
    return 0;
}

static struct browse_folder_info theme_folder = { THEME_DIR, SHOW_CFG };
static struct browse_folder_info font_folder = { FONT_DIR, SHOW_FONT };
static struct browse_folder_info lang_folder = { LANG_DIR, SHOW_LNG };

static int go_themes(void)   { return browse_folder(&theme_folder); }
static int go_fonts(void)    { return browse_folder(&font_folder); }
static int go_langs(void)    { return browse_folder(&lang_folder); }
static int go_time(void)     { return time_screen(NULL); }
static int go_about(void)    { return rockbox_info_screen(); }

static int go_advanced(void)
{
    return do_menu(&main_menu_, NULL, NULL, false);
}

/* Settings: a root list of categories, each one a panel of inline
 * widgets. Nothing nests deeper, except dedicated screens (equalizer,
 * browsers, clock, info). Headers group rows inside a category. */

static const struct panel_row sound_rows[] = {
    PANEL_ROW_GO(ID2P(LANG_EQUALIZER), go_equalizer),
    PANEL_ROW_GO(ID2P(LANG_VOLUME_LIMIT), go_volume_limit),
    PANEL_ROW_HEADER(ID2P(LANG_HEADPHONES)),
    PANEL_ROW_SETTING(ID2P(LANG_HEADPHONE_PLUG_RESUME),
                      &global_settings.unplug_resume),
};

static const struct panel_row display_rows[] = {
    PANEL_ROW_SETTING(ID2P(LANG_BRIGHTNESS), &global_settings.brightness),
    PANEL_ROW_SETTING(ID2P(LANG_BACKLIGHT), &global_settings.backlight_timeout),
    PANEL_ROW_HEADER(ID2P(LANG_APPEARANCE)),
    PANEL_ROW_GO(ID2P(LANG_CUSTOM_THEME), go_themes),
    PANEL_ROW_GO(ID2P(LANG_CUSTOM_FONT), go_fonts),
};

static const struct panel_row system_rows[] = {
    PANEL_ROW_SETTING(ID2P(LANG_POWEROFF_IDLE), &global_settings.poweroff),
    PANEL_ROW_GO(ID2P(LANG_TIME_MENU), go_time),
    PANEL_ROW_GO(ID2P(LANG_LANGUAGE), go_langs),
    PANEL_ROW_HEADER(ID2P(LANG_LIBRARY)),
    PANEL_ROW_SETTING(ID2P(LANG_TAGCACHE_AUTOUPDATE),
                      &global_settings.tagcache_autoupdate),
    PANEL_ROW_HEADER(ID2P(LANG_ABOUT)),
    PANEL_ROW_GO(ID2P(LANG_ROCKBOX_INFO), go_about),
};

static int go_sound(void)
{
    return panel_screen(ID2P(LANG_SOUND), sound_rows, ARRAYLEN(sound_rows));
}

static int go_display(void)
{
    return panel_screen(ID2P(LANG_DISPLAY), display_rows,
                        ARRAYLEN(display_rows));
}

static int go_system(void)
{
    return panel_screen(ID2P(LANG_SYSTEM), system_rows, ARRAYLEN(system_rows));
}

static const struct panel_row settings_rows[] = {
    PANEL_ROW_GO(ID2P(LANG_SOUND), go_sound),
    PANEL_ROW_GO(ID2P(LANG_DISPLAY), go_display),
    PANEL_ROW_GO(ID2P(LANG_SYSTEM), go_system),
    PANEL_ROW_GO(ID2P(LANG_ADVANCED), go_advanced),
};

int settings_panel_screen(void *param)
{
    (void)param;
    return panel_screen(ID2P(LANG_SETTINGS), settings_rows,
                        ARRAYLEN(settings_rows));
}
