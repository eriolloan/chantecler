/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Podcasts: a database-driven episode browser with per-episode state
 * (unplayed / in progress / played) derived from the runtime data the
 * autoresume machinery already stores.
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
#include <string.h>
#include "string-extra.h"
#include <stdlib.h>
#include <limits.h>
#include "config.h"
#include "lang.h"
#include "action.h"
#include "list.h"
#include "splash.h"
#include "settings.h"
#include "settings_list.h"
#include "tagcache.h"
#include "playlist.h"
#include "audio.h"
#include "playback.h"
#include "pathfuncs.h"
#include "appevents.h"
#include "core_alloc.h"
#include "misc.h"
#include "talk.h"
#include "icons.h"
#include "root_menu.h"
#include "file.h"
#include "tdspeed.h"
#include "sound.h"
#include "podcasts.h"

#define PC_MAX_SHOWS   50
#define PC_MAX_EPS    300
#define PC_MARGIN       4
#define PC_BAR_W       42
#define PC_GAP          6

enum pc_state { PC_UNPLAYED = 0, PC_IN_PROGRESS, PC_PLAYED };

struct pc_show {
    char name[52];
    int unread;
    int in_progress;
    int total;
    long latest;            /* newest episode mtime */
};

struct pc_episode {
    int idx_id;             /* tagcache master index */
    int show;
    unsigned char state;
    char title[64];
    char path[MAX_PATH];
    long length;            /* ms */
    long elapsed;           /* resume position, ms */
    long mtime;
    long lastplayed;
};

struct pc_data {
    int show_count;
    int ep_count;
    struct pc_show shows[PC_MAX_SHOWS];
    struct pc_episode eps[PC_MAX_EPS];
};

enum pc_mode { PC_MODE_SHOWS, PC_MODE_EPISODES, PC_MODE_IN_PROGRESS };

struct pc_list {
    struct pc_data *d;
    enum pc_mode mode;
    int show;                 /* PC_MODE_EPISODES only */
    int rows;
    bool has_inprogress;      /* PC_MODE_SHOWS: row 0 is "In Progress" */
    int map[PC_MAX_EPS];      /* row -> episode index (episode modes) */
};

static int pc_handle = -1;

/* directories whose files are episodes, ':'-separated, case-insensitive */
#define PC_DIRS "/podcasts"

/* database paths carry a volume specifier, playback paths don't */
static const char *pc_relpath(const char *path)
{
#ifdef HAVE_MULTIVOLUME
    path_strip_volume(path, &path, false);
#endif
    return path;
}

/* name of the directory the file sits in, empty at the list root */
static void pc_folder(const char *relpath, char *buf, size_t buflen)
{
    const char *base = strrchr(relpath, '/');
    if (!base || base == relpath)
    {
        buf[0] = '\0';
        return;
    }
    const char *start = base;
    while (start > relpath && start[-1] != '/')
        start--;
    strlcpy(buf, start, MIN(buflen, (size_t)(base - start) + 1));
}

/* a tag the file doesn't carry reads back as UNTAGGED: treat it as
 * absent so the caller can fall back */
static bool pc_retrieve(struct tagcache_search *tcs, int tag,
                        char *buf, size_t buflen)
{
    if (!tagcache_retrieve(tcs, tcs->idx_id, tag, buf, buflen)
        || !buf[0] || !strcmp(buf, UNTAGGED))
    {
        buf[0] = '\0';
        return false;
    }
    return true;
}

/* ---- data ---- */

static int pc_show_lookup(struct pc_data *d, const char *name)
{
    for (int i = 0; i < d->show_count; i++)
        if (!strcasecmp(d->shows[i].name, name))
            return i;
    if (d->show_count >= PC_MAX_SHOWS)
        return -1;
    struct pc_show *s = &d->shows[d->show_count];
    memset(s, 0, sizeof(*s));
    strlcpy(s->name, name, sizeof(s->name));
    return d->show_count++;
}

static int pc_cmp_mtime(const void *a, const void *b)
{
    const struct pc_episode *ea = a, *eb = b;
    if (ea->mtime != eb->mtime)
        return (eb->mtime > ea->mtime) ? 1 : -1;
    return strcasecmp(ea->title, eb->title);
}

static bool pc_scan(struct pc_data *d)
{
    struct tagcache_search tcs;
    char buf[MAX_PATH];
    /* the playing track's DB entry lags until it is unloaded: overlay
     * its live position */
    struct mp3entry *cur = audio_status() ? audio_current_track() : NULL;

    d->show_count = d->ep_count = 0;

    if (!tagcache_search(&tcs, tag_filename))
        return false;

    while (d->ep_count < PC_MAX_EPS
           && tagcache_get_next(&tcs, buf, sizeof(buf)))
    {
        if (!path_in_dir_list(buf, PC_DIRS))
            continue;

        struct pc_episode *ep = &d->eps[d->ep_count];
        memset(ep, 0, sizeof(*ep));
        ep->idx_id = tcs.idx_id;
        strlcpy(ep->path, buf, sizeof(ep->path));
        const char *rel = pc_relpath(ep->path);

        if (!pc_retrieve(&tcs, tag_title, ep->title, sizeof(ep->title)))
        {
            const char *base = strrchr(rel, '/');
            strlcpy(ep->title, base ? base + 1 : rel, sizeof(ep->title));
        }

        /* one show per album tag, else per containing directory */
        char show[sizeof(d->shows[0].name)];
        if (!pc_retrieve(&tcs, tag_album, show, sizeof(show)))
        {
            pc_folder(rel, show, sizeof(show));
            if (!show[0])
                strlcpy(show, str(LANG_PODCASTS), sizeof(show));
        }
        ep->show = pc_show_lookup(d, show);
        if (ep->show < 0)
            continue;

        ep->length     = tagcache_get_numeric(&tcs, tag_length);
        ep->mtime      = tagcache_get_numeric(&tcs, tag_mtime);
        ep->lastplayed = tagcache_get_numeric(&tcs, tag_lastplayed);
        long playcount = tagcache_get_numeric(&tcs, tag_playcount);
        long elapsed   = tagcache_get_numeric(&tcs, tag_lastelapsed);
        long offset    = tagcache_get_numeric(&tcs, tag_lastoffset);

        if (cur && !strcasecmp(pc_relpath(cur->path), rel))
        {
            elapsed = cur->elapsed;
            offset = elapsed > 0 ? 1 : 0;
            ep->lastplayed = LONG_MAX;  /* top of the In Progress list */
        }

        if (elapsed > 0 || offset > 0)
        {
            ep->state = PC_IN_PROGRESS;
            ep->elapsed = elapsed;
        }
        else
            ep->state = (playcount > 0) ? PC_PLAYED : PC_UNPLAYED;

        struct pc_show *s = &d->shows[ep->show];
        s->total++;
        if (ep->state == PC_UNPLAYED)
            s->unread++;
        else if (ep->state == PC_IN_PROGRESS)
            s->in_progress++;
        if (ep->mtime > s->latest)
            s->latest = ep->mtime;

        d->ep_count++;
    }
    tagcache_search_finish(&tcs);

    qsort(d->eps, d->ep_count, sizeof(*d->eps), pc_cmp_mtime);

    /* shows ordered by most recently updated: remap indices */
    int order[PC_MAX_SHOWS], remap[PC_MAX_SHOWS];
    for (int i = 0; i < d->show_count; i++)
        order[i] = i;
    for (int i = 1; i < d->show_count; i++)
    {
        int o = order[i], j = i;
        while (j > 0 && d->shows[order[j-1]].latest < d->shows[o].latest)
        {
            order[j] = order[j-1];
            j--;
        }
        order[j] = o;
    }
    struct pc_show sorted[PC_MAX_SHOWS];
    for (int i = 0; i < d->show_count; i++)
    {
        sorted[i] = d->shows[order[i]];
        remap[order[i]] = i;
    }
    memcpy(d->shows, sorted, d->show_count * sizeof(*sorted));
    for (int i = 0; i < d->ep_count; i++)
        d->eps[i].show = remap[d->eps[i].show];

    return true;
}

static void pc_recount(struct pc_data *d)
{
    for (int i = 0; i < d->show_count; i++)
        d->shows[i].unread = d->shows[i].in_progress = 0;
    for (int i = 0; i < d->ep_count; i++)
    {
        if (d->eps[i].state == PC_UNPLAYED)
            d->shows[d->eps[i].show].unread++;
        else if (d->eps[i].state == PC_IN_PROGRESS)
            d->shows[d->eps[i].show].in_progress++;
    }
}

static int pc_in_progress_count(struct pc_data *d)
{
    int n = 0;
    for (int i = 0; i < d->ep_count; i++)
        if (d->eps[i].state == PC_IN_PROGRESS)
            n++;
    return n;
}

static void pc_build(struct pc_list *l)
{
    struct pc_data *d = l->d;
    l->rows = 0;

    switch (l->mode)
    {
        case PC_MODE_SHOWS:
            l->has_inprogress = pc_in_progress_count(d) > 0;
            l->rows = d->show_count + (l->has_inprogress ? 1 : 0);
            break;
        case PC_MODE_EPISODES:
            for (int i = 0; i < d->ep_count; i++)
                if (d->eps[i].show == l->show)
                    l->map[l->rows++] = i;
            break;
        case PC_MODE_IN_PROGRESS:
            for (int i = 0; i < d->ep_count; i++)
            {
                if (d->eps[i].state != PC_IN_PROGRESS)
                    continue;
                /* insertion sort by lastplayed, most recent first */
                int j = l->rows++;
                while (j > 0
                       && d->eps[l->map[j-1]].lastplayed
                          < d->eps[i].lastplayed)
                {
                    l->map[j] = l->map[j-1];
                    j--;
                }
                l->map[j] = i;
            }
            break;
    }
}

static struct pc_episode *pc_row_ep(struct pc_list *l, int row)
{
    return &l->d->eps[l->map[row]];
}

/* ---- drawing ---- */

static long pc_remaining_min(const struct pc_episode *ep)
{
    long rem = ep->length - ep->elapsed;
    if (rem < 0)
        rem = 0;
    return (rem + 59999) / 60000;
}

static const char *pc_name_cb(int row, void *data,
                              char *buffer, size_t buffer_len)
{
    struct pc_list *l = data;
    (void)buffer; (void)buffer_len;

    if (l->mode == PC_MODE_SHOWS)
    {
        if (l->has_inprogress)
        {
            if (row == 0)
                return str(LANG_IN_PROGRESS);
            row--;
        }
        return l->d->shows[row].name;
    }
    return pc_row_ep(l, row)->title;
}

static void pc_listdraw(struct list_putlineinfo_t *info)
{
    struct screen *display = info->display;
    struct viewport *vp = info->vp;
    struct line_desc *linedes = info->linedes;
    struct pc_list *l = info->list->data;
    int x = info->x, y = info->y;
    int line_height = linedes->height;
    int row = info->line;

    if (info->is_title)
    {
        display->put_line(x, y, linedes, "$t", info->dsp_text);
        return;
    }

    /* what goes on the right, and how wide it is */
    char side[16] = "";
    bool dot = false, bar = false;
    long frac_num = 0, frac_den = 1;

    if (l->mode == PC_MODE_SHOWS)
    {
        if (l->has_inprogress && row == 0)
            snprintf(side, sizeof(side), "%d", pc_in_progress_count(l->d));
        else
        {
            int show = row - (l->has_inprogress ? 1 : 0);
            if (l->d->shows[show].unread > 0)
                snprintf(side, sizeof(side), "%d",
                         l->d->shows[show].unread);
        }
    }
    else
    {
        struct pc_episode *ep = pc_row_ep(l, row);
        switch (ep->state)
        {
            case PC_UNPLAYED:
                dot = true;
                break;
            case PC_IN_PROGRESS:
                bar = true;
                snprintf(side, sizeof(side), "%ld %s",
                         pc_remaining_min(ep),
                         unit_strings_core[UNIT_MIN]);
                frac_num = ep->elapsed;
                frac_den = MAX(ep->length, 1);
                break;
            default:
                break;
        }
    }

    int widget_w = 0;
    int tw = 0, th;
    if (side[0])
        display->getstringsize(side, &tw, &th);
    if (bar)
        widget_w = PC_BAR_W + (tw ? tw + PC_GAP : 0);
    else if (dot)
        widget_w = MAX(5, line_height / 3);
    else if (side[0])
        widget_w = tw;

    /* selector bar at full width, then the clipped label */
    display->put_line(x, y, linedes, "$t", "");

    struct line_desc overlay = *linedes;
    overlay.scroll = false;
    if (linedes->style & STYLE_INVERT)
        overlay.style = STYLE_INVERT;
    else if (linedes->style & (STYLE_COLORBAR|STYLE_GRADIENT|STYLE_COLORED))
        overlay.style = STYLE_NONE | STYLE_COLORED;
    else
        overlay.style = STYLE_NONE;

    if (widget_w > 0)
    {
        struct viewport label_vp = *vp;
        label_vp.width = vp->width - widget_w - 2 * PC_MARGIN;
        struct viewport *saved = display->set_viewport(&label_vp);
        display->put_line(x, y, &overlay, "$*s$*t", info->item_indent,
                          info->item_offset, info->dsp_text);
        display->set_viewport(saved);
    }
    else
        display->put_line(x, y, &overlay, "$*s$*t", info->item_indent,
                          info->item_offset, info->dsp_text);

    if (bar)
    {
        int bh = MAX(5, line_height - 10);
        int bx = vp->width - PC_MARGIN - PC_BAR_W;
        int by = y + (line_height - bh) / 2;
        display->drawrect(bx, by, PC_BAR_W, bh);
        int fill = (PC_BAR_W - 4) * frac_num / frac_den;
        if (fill > 0)
            display->fillrect(bx + 2, by + 2, fill, bh - 4);
        if (side[0])
            display->put_line(bx - PC_GAP - tw, y, &overlay, "$t", side);
    }
    else if (dot)
    {
        int s = widget_w;
        display->fillrect(vp->width - PC_MARGIN - s,
                          y + (line_height - s) / 2, s, s);
    }
    else if (side[0])
        display->put_line(vp->width - PC_MARGIN - tw, y, &overlay,
                          "$t", side);
}

/* ---- actions ---- */

static bool pc_play(struct pc_list *l, int row)
{
    struct pc_data *d = l->d;
    int target = l->map[row];
    int show = d->eps[target].show;
    int start = 0, n = 0;

    if (playlist_create(NULL, NULL) < 0)
        return false;

    for (int i = 0; i < d->ep_count; i++)
    {
        if (d->eps[i].show != show)
            continue;
        if (i == target)
            start = n;
        if (playlist_insert_track(NULL, d->eps[i].path,
                                  PLAYLIST_INSERT_LAST, false, true) < 0)
            return false;
        n++;
    }
    if (n == 0)
        return false;
    playlist_start(start, 0, 0);
    return true;
}

static void pc_toggle_played(struct pc_list *l, int row)
{
    struct pc_episode *ep = pc_row_ep(l, row);
    bool played = (ep->state == PC_PLAYED);

    tagcache_update_numeric(ep->idx_id, tag_playcount, played ? 0 : 1);
    tagcache_update_numeric(ep->idx_id, tag_lastelapsed, 0);
    tagcache_update_numeric(ep->idx_id, tag_lastoffset, 0);

    ep->state = played ? PC_UNPLAYED : PC_PLAYED;
    ep->elapsed = 0;
    pc_recount(l->d);
    splash(HZ, played ? ID2P(LANG_MARKED_UNPLAYED) : ID2P(LANG_MARKED_PLAYED));
}

static const char *pc_title(struct pc_list *l)
{
    switch (l->mode)
    {
        case PC_MODE_EPISODES:
            return l->d->shows[l->show].name;
        case PC_MODE_IN_PROGRESS:
            return str(LANG_IN_PROGRESS);
        default:
            return str(LANG_PODCASTS);
    }
}

int podcasts_screen(void *param)
{
    (void)param;

    if (!db_ensure_ready())
        return GO_TO_PREVIOUS;

    pc_handle = core_alloc(sizeof(struct pc_data));
    if (pc_handle < 0)
        return GO_TO_PREVIOUS;
    core_pin(pc_handle);    /* raw pointers in use until we free */

    static struct pc_list l;
    l.d = core_get_data(pc_handle);
    l.mode = PC_MODE_SHOWS;

    if (!pc_scan(l.d) || l.d->ep_count == 0)
    {
        splash(HZ*2, ID2P(LANG_PODCASTS_EMPTY));
        core_unpin(pc_handle);
        core_free(pc_handle);
        pc_handle = -1;
        return GO_TO_PREVIOUS;
    }
    pc_build(&l);

    struct gui_synclist lists;
    int ret = GO_TO_ROOT;
    int selected[2] = {0, 0};   /* remembered per level */

    gui_synclist_init(&lists, pc_name_cb, &l, false, 1, NULL);
    lists.callback_draw_item = pc_listdraw;
    lists.show_icons = false;
    gui_synclist_set_nb_items(&lists, l.rows);
    gui_synclist_set_title(&lists, pc_title(&l), Icon_Audio);
    gui_synclist_select_item(&lists, 0);
    gui_synclist_draw(&lists);

    while (1)
    {
        int action = get_action(CONTEXT_LIST, TIMEOUT_BLOCK);
        if (gui_synclist_do_button(&lists, &action))
            continue;

        int row = gui_synclist_get_sel_pos(&lists);

        switch (action)
        {
            case ACTION_STD_OK:
                if (l.mode == PC_MODE_SHOWS)
                {
                    selected[0] = row;
                    if (l.has_inprogress && row == 0)
                        l.mode = PC_MODE_IN_PROGRESS;
                    else
                    {
                        l.mode = PC_MODE_EPISODES;
                        l.show = row - (l.has_inprogress ? 1 : 0);
                    }
                    pc_build(&l);
                    gui_synclist_set_nb_items(&lists, l.rows);
                    gui_synclist_set_title(&lists, pc_title(&l), Icon_Audio);
                    gui_synclist_select_item(&lists, selected[1] = 0);
                    gui_synclist_draw(&lists);
                }
                else if (l.rows > 0 && pc_play(&l, row))
                {
                    ret = GO_TO_WPS;
                    goto exit;
                }
                break;

            case ACTION_STD_CONTEXT:
                if (l.mode != PC_MODE_SHOWS && l.rows > 0)
                {
                    pc_toggle_played(&l, row);
                    if (l.mode == PC_MODE_IN_PROGRESS)
                    {
                        pc_build(&l);
                        if (l.rows == 0)
                        {   /* list emptied: fall back to shows */
                            l.mode = PC_MODE_SHOWS;
                            pc_build(&l);
                        }
                        gui_synclist_set_nb_items(&lists, l.rows);
                        gui_synclist_set_title(&lists, pc_title(&l),
                                               Icon_Audio);
                        if (row >= l.rows)
                            row = l.rows - 1;
                        gui_synclist_select_item(&lists, MAX(row, 0));
                    }
                    gui_synclist_draw(&lists);
                }
                break;

            case ACTION_STD_CANCEL:
                if (l.mode == PC_MODE_SHOWS)
                    goto exit;
                l.mode = PC_MODE_SHOWS;
                pc_build(&l);
                gui_synclist_set_nb_items(&lists, l.rows);
                gui_synclist_set_title(&lists, pc_title(&l), Icon_Audio);
                gui_synclist_select_item(&lists,
                        MIN(selected[0], l.rows - 1));
                gui_synclist_draw(&lists);
                break;

            default:
                if (default_event_handler(action) == SYS_USB_CONNECTED)
                {
                    ret = GO_TO_ROOT;
                    goto exit;
                }
                break;
        }
    }

exit:
    core_unpin(pc_handle);
    core_free(pc_handle);
    pc_handle = -1;
    return ret;
}

/* ---- playback speed for spoken-word tracks ---- */

static void pc_track_change_cb(unsigned short id, void *data)
{
    (void)id;
    struct track_event *ev = data;

    if (!dsp_timestretch_available() || !ev->id3)
        return;

    int pct = path_matches_autoresume(ev->id3->path)
                  ? global_settings.podcast_speed : 100;
    dsp_set_timestretch(PITCH_SPEED_100 * pct / 100);
}

void podcasts_apply_speed(void)
{
    if (!dsp_timestretch_available())
        return;
    dsp_set_timestretch(PITCH_SPEED_100
                        * global_settings.podcast_speed / 100);
}

void podcasts_init(void)
{
    add_event(PLAYBACK_EVENT_TRACK_CHANGE, pc_track_change_cb);
}
