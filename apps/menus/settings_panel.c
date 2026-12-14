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
#include "root_menu.h"
#include "screens.h"

extern const struct menu_item_ex main_menu_; /* legacy settings tree */
int time_screen(void *ignored);              /* time_menu.c */
int rockbox_info_screen(void);               /* main_menu.c */
int show_legal(void);                        /* main_menu.c */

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
/* screens of the root loop: the panel hands them over */
static int go_files(void)    { return GO_TO_FILEBROWSER; }
static int go_plugins(void)  { return GO_TO_BROWSEPLUGINS; }

static int go_advanced(void)
{
    return do_menu(&main_menu_, NULL, NULL, false);
}

/* System: a root list of categories, each one a panel of inline
 * widgets, plus Files and Plugins. Nothing nests deeper, except dedicated
 * screens (equalizer, browsers, clock, info). Headers group rows inside a
 * category. */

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

static const struct panel_row general_rows[] = {
    PANEL_ROW_SETTING(ID2P(LANG_POWEROFF_IDLE), &global_settings.poweroff),
    PANEL_ROW_GO(ID2P(LANG_TIME_MENU), go_time),
    PANEL_ROW_GO(ID2P(LANG_LANGUAGE), go_langs),
    PANEL_ROW_HEADER(ID2P(LANG_LIBRARY)),
    PANEL_ROW_SETTING(ID2P(LANG_TAGCACHE_AUTOUPDATE),
                      &global_settings.tagcache_autoupdate),
    PANEL_ROW_HEADER(ID2P(LANG_ABOUT)),
    PANEL_ROW_GO(ID2P(LANG_ROCKBOX_INFO), go_about),
    PANEL_ROW_GO(ID2P(LANG_RUNNING_TIME), view_runtime),
    PANEL_ROW_GO(ID2P(LANG_LEGAL_NOTICES), show_legal),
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

static int go_general(void)
{
    return panel_screen(ID2P(LANG_GENERAL), general_rows,
                        ARRAYLEN(general_rows));
}

static const struct panel_row system_rows[] = {
    PANEL_ROW_GO(ID2P(LANG_SOUND), go_sound),
    PANEL_ROW_GO(ID2P(LANG_DISPLAY), go_display),
    PANEL_ROW_GO(ID2P(LANG_GENERAL), go_general),
    PANEL_ROW_GO(ID2P(LANG_DIR_BROWSER), go_files),
    PANEL_ROW_GO(ID2P(LANG_PLUGINS), go_plugins),
    PANEL_ROW_GO(ID2P(LANG_ADVANCED), go_advanced),
};

int system_panel_go(int lang)
{
    static const struct { const struct panel_row *rows; int n; } panels[] = {
        { system_rows, ARRAYLEN(system_rows) },
        { sound_rows, ARRAYLEN(sound_rows) },
        { display_rows, ARRAYLEN(display_rows) },
        { general_rows, ARRAYLEN(general_rows) },
    };
    for (unsigned p = 0; p < ARRAYLEN(panels); p++)
        for (int i = 0; i < panels[p].n; i++)
        {
            const struct panel_row *row = &panels[p].rows[i];
            if (row->type != PANEL_GO || row->label != ID2P(lang))
                continue;
            int ret = row->go();
            /* Files and Plugins are screens of the root loop; the others
               return 0 or their menu's result once closed */
            if ((ret == GO_TO_FILEBROWSER && row->go == go_files)
                || ret == GO_TO_BROWSEPLUGINS || ret == GO_TO_WPS
                || ret == GO_TO_PLUGIN || ret == GO_TO_PLAYLIST_VIEWER
                || ret == GO_TO_PREVIOUS_MUSIC || ret == MENU_ATTACHED_USB)
                return ret;
            return GO_TO_PREVIOUS;
        }
    return GO_TO_PREVIOUS;
}

int system_panel_screen(void *param)
{
    (void)param;
    return panel_screen(ID2P(LANG_SYSTEM), system_rows,
                        ARRAYLEN(system_rows));
}
