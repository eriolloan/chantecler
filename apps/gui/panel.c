/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Settings panel: a flat list mixing group headers, settings rendered as
 * inline widgets (switch, cycled value, slider) and screen links, so one
 * screen can replace a tree of menus and yes/no screens.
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
#include "lang.h"
#include "action.h"
#include "settings.h"
#include "settings_list.h"
#include "option_select.h"
#include "sound.h"
#include "misc.h"
#include "list.h"
#include "line.h"
#include "viewport.h"
#include "panel.h"
#include "root_menu.h"

#define PANEL_MARGIN      4   /* gap between widgets and the right edge */
#define PANEL_SLIDER_W   50   /* slider track width */
#define PANEL_VALUE_GAP   6   /* gap between value text and its widget */

struct panel {
    const struct panel_row *rows;
    int count;
    bool editing;     /* the selected slider has captured the wheel */
};

static const struct settings_list *row_setting(const struct panel_row *row)
{
    return find_setting(row->setting_var);
}

/* A slider edits in place with the wheel; everything else acts on select. */
static bool row_is_slider(const struct panel_row *row)
{
    if (row->type != PANEL_SETTING)
        return false;
    int flags = row_setting(row)->flags;
    return (flags & F_INT_SETTING) == F_INT_SETTING
        || (flags & F_T_SOUND) == F_T_SOUND;
}

static bool panel_selectable_cb(int item, void *data)
{
    struct panel *p = data;
    return p->rows[item].type != PANEL_HEADER;
}

static const char *panel_name_cb(int item, void *data,
                                 char *buffer, size_t buffer_len)
{
    (void)buffer; (void)buffer_len;
    struct panel *p = data;
    return P2STR(p->rows[item].label);
}

/* draw an on/off switch, right-aligned, vertically centered */
static void draw_switch(struct screen *display, struct viewport *vp,
                        int y, int line_height, bool on)
{
    int h = MIN(line_height - 4, 14);
    int w = 2 * h - 4;
    int x = vp->width - w - PANEL_MARGIN;
    int yy = y + (line_height - h) / 2;
    int knob = h - 4;

    display->drawrect(x, yy, w, h);
    if (on) /* filled track, knob punched out on the right */
    {
        display->fillrect(x, yy, w, h);
        display->set_drawmode(DRMODE_SOLID | DRMODE_INVERSEVID);
        display->fillrect(x + w - knob - 2, yy + 2, knob, knob);
        display->set_drawmode(DRMODE_SOLID);
    }
    else    /* hollow track, solid knob on the left */
        display->fillrect(x + 2, yy + 2, knob, knob);
}

/* draw a value bar, right-aligned; steps/step come from the setting */
static void draw_slider(struct screen *display, struct viewport *vp,
                        int y, int line_height, int count, int val,
                        bool editing)
{
    int h = MIN(line_height - 6, 9);
    int w = PANEL_SLIDER_W;
    int x = vp->width - w - PANEL_MARGIN;
    int yy = y + (line_height - h) / 2;

    display->drawrect(x, yy, w, h);
    if (count > 1)
        display->fillrect(x, yy, 2 + (w - 2) * val / (count - 1), h);
    if (editing) /* second frame around the track to show the capture */
        display->drawrect(x - 2, yy - 2, w + 4, h + 4);
}

/* width the row's right-aligned widget wants, so the label clips clear
 * of it; 0 for full-width rows */
static int panel_widget_width(struct screen *display, struct panel *p,
                              const struct panel_row *row, int line_height)
{
    int tw, th;
    switch (row->type)
    {
        case PANEL_GO:
            display->getstringsize(">", &tw, &th);
            return tw;
        case PANEL_SETTING:
        {
            const struct settings_list *setting = row_setting(row);
            char buf[32];
            const char *str = option_get_valuestring(setting, buf,
                    sizeof(buf), *(int *)setting->setting);
            display->getstringsize(str, &tw, &th);
            if ((setting->flags & F_BOOL_SETTING) == F_BOOL_SETTING)
                return tw + PANEL_VALUE_GAP + 2 * MIN(line_height - 4, 14) - 4;
            if (row_is_slider(row))
                return tw + PANEL_VALUE_GAP + PANEL_SLIDER_W + 4;
            return tw; /* choice/table: value text only */
        }
        default:
            return 0;
    }
    (void)p;
}

static void panel_listdraw(struct list_putlineinfo_t *info)
{
    struct screen *display = info->display;
    struct viewport *vp = info->vp;
    struct line_desc *linedes = info->linedes;
    struct gui_synclist *list = info->list;
    struct panel *p = list->data;
    int x = info->x, y = info->y;

    if (info->is_title)
    {
        display->put_line(x, y, linedes, "$t", info->dsp_text);
        return;
    }

    const struct panel_row *row = &p->rows[info->line];
    int line_height = linedes->height;
    int widget_w = panel_widget_width(display, p, row, line_height);

    /* line decoration (selector bar) at full width, then the label
     * clipped to the space the widget leaves free */
    display->put_line(x, y, linedes, "$t", "");

    struct line_desc overlay = *linedes;
    overlay.scroll = false;
    /* undecorated, but the text must keep the selector's text color */
    if (linedes->style & STYLE_INVERT)
        overlay.style = STYLE_INVERT;
    else if (linedes->style & (STYLE_COLORBAR|STYLE_GRADIENT|STYLE_COLORED))
        overlay.style = STYLE_NONE | STYLE_COLORED;
    else
        overlay.style = STYLE_NONE;

    if (widget_w > 0)
    {
        struct viewport label_vp = *vp;
        label_vp.width = vp->width - widget_w - 2 * PANEL_MARGIN;
        struct viewport *saved = display->set_viewport(&label_vp);
        display->put_line(x, y, &overlay, "$*s$*t", info->item_indent,
                          info->item_offset, info->dsp_text);
        display->set_viewport(saved);
    }
    else
        display->put_line(x, y, &overlay, "$*s$*t", info->item_indent,
                          info->item_offset, info->dsp_text);

    switch (row->type)
    {
        case PANEL_HEADER:
        {   /* separator line from the label to the right edge */
            int tw, th;
            display->getstringsize(info->dsp_text, &tw, &th);
            int lx = x + info->item_indent + tw + 6;
            if (lx < vp->width - PANEL_MARGIN)
                display->hline(lx, vp->width - PANEL_MARGIN,
                               y + line_height / 2);
            break;
        }
        case PANEL_GO:
            display->put_line(vp->width - widget_w - PANEL_MARGIN, y,
                              &overlay, "$t", ">");
            break;
        case PANEL_SETTING:
        {
            const struct settings_list *setting = row_setting(row);
            char buf[32];
            const char *str = option_get_valuestring(setting, buf,
                    sizeof(buf), *(int *)setting->setting);
            bool is_bool = (setting->flags & F_BOOL_SETTING) == F_BOOL_SETTING;
            bool is_slider = row_is_slider(row);

            if (is_bool || is_slider)
            {
                /* value text, right-aligned against the widget's left edge */
                int gw = is_bool ? 2 * MIN(line_height - 4, 14) - 4
                                 : PANEL_SLIDER_W;
                int tw, th;
                display->getstringsize(str, &tw, &th);
                display->put_line(vp->width - PANEL_MARGIN - gw
                                  - PANEL_VALUE_GAP - tw, y, &overlay,
                                  "$t", str);
                if (is_bool)
                    draw_switch(display, vp, y, line_height,
                                *(bool *)setting->setting);
                else
                {
                    int count, val;
                    if (get_setting_info_for_bar(setting, 0, &count, &val))
                        draw_slider(display, vp, y, line_height, count, val,
                                    p->editing && info->is_selected);
                }
            }
            else /* choice/table: the value, as text */
                display->put_line(vp->width - widget_w - PANEL_MARGIN, y,
                                  &overlay, "$t", str);
            break;
        }
    }
}

/* step an int/sound setting without the wrap option_select_next_val does:
 * a slider pinned at an end stays there */
void panel_step_setting(const struct settings_list *setting, int dir)
{
    int *value = setting->setting;
    if ((setting->flags & F_INT_SETTING) == F_INT_SETTING)
    {
        const struct int_setting *info = setting->int_setting;
        int step = info->step * (info->step < 0 ? -dir : dir);
        int lo = MIN(info->min, info->max), hi = MAX(info->min, info->max);
        *value = MIN(MAX(*value + step, lo), hi);
        if (info->option_callback)
            info->option_callback(*value);
    }
    else /* F_T_SOUND */
    {
        int id = setting->sound_setting->setting;
        *value = MIN(MAX(*value + dir * sound_steps(id), sound_min(id)),
                     sound_max(id));
        sound_set(id, *value);
    }
}

/* the panel that last handed over to another screen, and its row */
static const struct panel_row *resume_rows;
static int resume_sel;

int panel_screen(const unsigned char *title, const struct panel_row *rows,
                 int count)
{
    struct panel p = { rows, count, false };
    struct gui_synclist lists;
    int action;

    gui_synclist_init(&lists, panel_name_cb, &p, false, 1, NULL);
    lists.callback_draw_item = panel_listdraw;
    lists.callback_is_selectable = panel_selectable_cb;
    lists.show_icons = false;
    gui_synclist_set_nb_items(&lists, count);
    gui_synclist_set_title(&lists, P2STR(title), Icon_Submenu_Entered);
    /* back from a screen the panel handed over: same row as when it left */
    gui_synclist_select_item(&lists, rows == resume_rows ? resume_sel : 0);
    resume_rows = NULL;
    gui_synclist_draw(&lists);

    while (1)
    {
        action = get_action(CONTEXT_LIST, TIMEOUT_BLOCK);
        const struct panel_row *row = &p.rows[gui_synclist_get_sel_pos(&lists)];

        /* an editing slider owns the wheel until select or back */
        if (p.editing)
        {
            switch (action)
            {
                case ACTION_STD_PREV:
                case ACTION_STD_PREVREPEAT:
                case ACTION_STD_NEXT:
                case ACTION_STD_NEXTREPEAT:
                    panel_step_setting(row_setting(row),
                        (action == ACTION_STD_NEXT
                         || action == ACTION_STD_NEXTREPEAT) ? 1 : -1);
                    gui_synclist_draw(&lists);
                    continue;
                case ACTION_STD_OK:
                case ACTION_STD_CANCEL:
                    p.editing = false;
                    settings_save();
                    gui_synclist_draw(&lists);
                    continue;
                default:
                    break;
            }
        }

        if (gui_synclist_do_button(&lists, &action))
            continue;

        switch (action)
        {
            case ACTION_STD_OK:
                if (row->type == PANEL_GO)
                {
                    int ret = row->go();
                    if (ret == GO_TO_WPS || ret == GO_TO_PLUGIN
                        || ret == GO_TO_PLAYLIST_VIEWER
                        || ret == GO_TO_PREVIOUS_MUSIC
                        || ret == GO_TO_FILEBROWSER
                        || ret == GO_TO_BROWSEPLUGINS)
                    {
                        resume_rows = rows;
                        resume_sel = gui_synclist_get_sel_pos(&lists);
                        return ret;
                    }
                    gui_synclist_set_title(&lists, P2STR(title),
                                           Icon_Submenu_Entered);
                    gui_synclist_draw(&lists);
                }
                else if (row_is_slider(row))
                {
                    p.editing = true;
                    gui_synclist_draw(&lists);
                }
                else /* switch or cycled value: advance and apply */
                {
                    option_select_next_val(row_setting(row), false, true);
                    settings_save();
                    gui_synclist_draw(&lists);
                }
                break;

            case ACTION_STD_CANCEL:
                return GO_TO_ROOT;

            default:
                if (default_event_handler(action) == SYS_USB_CONNECTED)
                    return GO_TO_ROOT;
                break;
        }
    }
}
