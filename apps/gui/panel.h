/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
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
#ifndef _GUI_PANEL_H_
#define _GUI_PANEL_H_

/* Settings panel: one flat list mixing group headers, settings rendered
 * as inline widgets and screen links.
 *
 * Settings rows render by their type: bool as an on/off switch toggled
 * by select; int and sound as a slider (select captures the wheel, which
 * then steps the value, select or back releases it); choice and table as
 * their value's text, select advancing to the next value. Every change
 * applies immediately through the setting's own callback and is saved. */

enum panel_row_type {
    PANEL_HEADER,   /* unselectable group caption */
    PANEL_SETTING,  /* inline widget bound to a settings_list entry */
    PANEL_GO,       /* opens another screen */
};

struct panel_row {
    enum panel_row_type type;
    /* ID2P(LANG_x) or a plain string */
    const unsigned char *label;
    /* PANEL_SETTING: the &global_settings.x the widget is bound to */
    const void *setting_var;
    /* PANEL_GO: opens the screen; its GO_TO_* return is honoured */
    int (*go)(void);
};

#define PANEL_ROW_HEADER(label)       { PANEL_HEADER, (const unsigned char*)(label), NULL, NULL }
#define PANEL_ROW_SETTING(label, var) { PANEL_SETTING, (const unsigned char*)(label), (var), NULL }
#define PANEL_ROW_GO(label, fn)       { PANEL_GO, (const unsigned char*)(label), NULL, (fn) }

/* Runs the panel; returns a GO_TO_* value for the root menu loop. */
int panel_screen(const unsigned char *title, const struct panel_row *rows,
                 int count);

/* step an int/sound setting without wrapping: pinned at the ends;
 * applies through the setting's callback */
struct settings_list;
void panel_step_setting(const struct settings_list *setting, int dir);

#endif /* _GUI_PANEL_H_ */
