/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2026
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

/* What a button does.

   handle() offers each press down one precedence: the keyboard, a
   lifted row, a full view, the quick screen, Now Playing and its
   parts, home, a panel's slider, then the browser's list. A handler
   may decline and let the press fall through, so the order is an
   offer, not a switch.

   The menus a long press opens are built here too, and what their
   rows do: Up next's menu, the browser's context menu, and Add
   Tracks' checking. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/art.h"
#include "shell/chrome.h"
#include "shell/clock.h"
#include "shell/diskuse.h"
#include "shell/eq.h"
#include "shell/grid.h"
#include "shell/home.h"
#include "shell/input.h"
#include "shell/keyboard.h"
#include "shell/langs.h"
#include "shell/layout.h"
#include "shell/legal.h"
#include "shell/loaders.h"
#include "shell/npdraw.h"
#include "shell/playlists.h"
#include "shell/queue.h"
#include "shell/rows.h"
#include "shell/scene.h"
#include "shell/shows.h"
#include "shell/stats.h"
#include "shell/trackinfo.h"
#include "shell/usbscreen.h"
#include "shell/widgets.h"

static void np_resume_open(void);
static void menu_reset(struct column *m, struct item *buf);
static void menu_add(struct column *m, int act, const char *name);

/* the previous queue takes the place of the one in place, which becomes
   the previous one when it played music; it resumes where it stood once
   Now Playing has opened */
static void pq_play(void)
{
    struct pqinfo prev, cur;
    if (!pq_read(&prev))
        return;
    bool keep = pq_capture(&cur);
    if (rb->audio_status())
        rb->audio_stop();
    bool ok;
    if (keep)
    {
        rb->remove(PQ_TMP);
        ok = rb->rename(PLAYLIST_CONTROL_FILE, PQ_TMP) == 0
             && rb->rename(PQ_FILE, PLAYLIST_CONTROL_FILE) == 0
             && rb->rename(PQ_TMP, PQ_FILE) == 0
             && pq_write(&cur);
    }
    else
    {
        rb->remove(PLAYLIST_CONTROL_FILE);
        ok = rb->rename(PQ_FILE, PLAYLIST_CONTROL_FILE) == 0;
        rb->remove(PQ_INFO);
    }
    /* the core resumes the playlist at the status' index */
    struct system_status *gs = rb->global_status;
    gs->resume_index = prev.index;
    gs->resume_crc32 = prev.crc;
    gs->resume_elapsed = prev.elapsed;
    gs->resume_offset = prev.offset;
    if (!ok || rb->playlist_resume() == -1)
    {
        play_failed(true);
        return;
    }
    resume_ok = false;
    np_resume_open();
    /* Recent under Now Playing: the queue that was playing is the
       previous one now */
    recent_sync();
}

/* SELECT on the previous queue: asked first when a queue plays */
static void pq_select(void)
{
    if (!playing_id3())
    {
        pq_play();
        return;
    }
    struct column *m = &cols[depth + 1];
    menu_reset(m, menu_items);
    m->ar = &arenas[depth + 1];
    menu_add(m, MA_CANCEL, "Cancel");
    menu_add(m, MA_PREVQ_OK, "Switch Queues");
    header_for(depth + 1);
    tick();
    start_level(depth + 1, "menu");
}

/* Add Tracks: row k of the tracks at level d checked, or not any more */
static bool at_check(const struct column *c, int k, int d, bool on)
{
    const char *file = c->items[k].file;
    int i = at_find(file);
    if (!on)
    {
        if (i >= 0)
        {
            at_drop(i);
            at_pack();
        }
        return true;
    }
    if (!at_add(file))
    {
        toast_show(TK_ERROR, TI_KIND, "Too many tracks", NULL);
        return false;
    }
    addt.last = k;
    addt.last_d = d;
    addt.last_up = cols[d - 1].sel;
    return true;
}

/* the track checked last, when it is one of the list at level d */
static int at_last(int d)
{
    return addt.last_d == d && addt.last_up == cols[d - 1].sel ? addt.last : -1;
}

/* Add Tracks, from a playlist's menu or from the row of an empty one: the
   library takes the browser's place, the playlist is kept by name */
static void addt_open(void)
{
    const struct column *c = &cols[cols[depth].kind == K_MENU ? depth - 1 : depth];
    if (c->kind == K_PLAYLISTS)
    {
        pl_path(&c->items[c->sel], addt.pl, sizeof(addt.pl));
        rb->strlcpy(addt.name, c->items[c->sel].name, sizeof(addt.name));
    }
    else
    {
        rb->strlcpy(addt.pl, pl_file, sizeof(addt.pl));
        rb->strlcpy(addt.name, cols[0].items[cols[0].sel].name, sizeof(addt.name));
    }
    scene_capture();
    plf_stop();
    psel.on = false;
    arenas[1].size -= PLTRACKS_MEM;
    addt.e = (struct asel *)(void *)(arenas[1].base + arenas[1].size);
    addt.n = 0;
    addt.str_used = 0;
    addt.last = -1;
    rb->memset(addt.cnt, 0, sizeof(addt.cnt));
    at_index();
    addt.on = true;
    reset_column(&cols[0], 0);
    cols[0].kind = K_ROOT;
    cols[0].items = root_items;
    cols[0].count = ARRAYLEN(root_items);
    ui.section = H_MUSIC;
    depth = 0;
    header_for(0);
    tick();
    go(TK_ADDT_OPEN, "add tracks");
}

/* the selected row: open, or play */
static void enter(void)
{
    struct column *c = &cols[depth];
    if (c->count == 0)
        return;
    if (c->kind == K_LANGS)
    {
        lang_pick(c);
        return;
    }
    if (rc_prev(c, c->sel))
    {
        if (!addt.on)
            pq_select();
        return;
    }
    if (c->kind == K_PLTRACKS && c->items[c->sel].sort == PT_ADD)
    {
        addt_open();
        return;
    }
    /* rows that are checked: SELECT checks */
    if (c->kind == K_PLTRACKS && psel.on)
    {
        psel_set(c->sel, !psel_has(c->sel));
        tick();
        header_for(depth);
        return;
    }
    if (c->kind == K_TRACKS && addt.on)
    {
        at_check(c, c->sel, depth, at_find(c->items[c->sel].file) < 0);
        tick();
        hdr_all();
        return;
    }
    if (c->kind == K_CHAPTERS)
    {
        bcol_copy(c);
        if (c->sel < bcol.count)
            book_start(c->sel, true);
        return;
    }
    if (c->kind == K_TRACKS || c->kind == K_EPISODES || c->kind == K_PLTRACKS)
    {
        /* the track playing: Now Playing, the queue left alone */
        struct mp3entry *cur = playing_id3();
        const char *file = c->items[c->sel].file;
        if (cur && file && !rb->strcasecmp(db_rel(cur->path), db_rel(file)))
        {
            np_toggle(true);
            return;
        }
        /* play the list from here. An episode under way resumes from
           its saved spot, as its row promises; handed over with the
           start, the buffering begins at the right byte */
        long el = 0, off = 0;
        if (c->kind == K_EPISODES && c->items[c->sel].sort == EP_PROG)
            ep_spot(c->items[c->sel].idx, &el, &off);
        /* Recent's queue row is no track: the ones under it start one
           lower in the queue made of them */
        int idx = c->sel - (c->count && rc_prev(c, 0) ? 1 : 0);
        launch_ask(c->kind == K_PLTRACKS ? LA_PLFILE : LA_LIST, c, false,
                   &c->items[c->sel], idx, el, off);
        return;
    }
    if (c->kind == K_PLAYLISTS && c->items[c->sel].sort == PL_NEW)
    {
        pl_new_open();
        return;
    }
    if (c->kind == K_PLAYLISTS && c->pick)
    {
        pick_add(&c->items[c->sel]);
        return;
    }
    if (depth >= MAX_LEVELS - 1)
        return;
    struct item *it = &c->items[c->sel];
    struct column *n = &cols[depth + 1];
    reset_column(n, depth + 1);

    if (c->kind == K_SETS)
    {
        panel_open(n, pcats[c->sel].rows, pcats[c->sel].n, &pst[0]);
        header_for(depth + 1);
        start_level(depth + 1, "enter");
        return;
    }
    if (c->kind == K_ROOT)
    {
        static const enum colkind next[] = { K_ARTISTS, K_ALBUMS, K_GENRES, K_TRACKS };
        n->kind = next[c->sel];
        n->recent = c->sel == 3;
    }
    else if (c->kind == K_PLAYLISTS)
    {
        n->kind = K_PLTRACKS;
        pl_path(it, pl_file, sizeof(pl_file));
    }
    else if (c->kind == K_BOOKS)
    {
        n->kind = K_CHAPTERS;
        n->show = it->key;
        rb->strlcpy(pod_art_path, it->file, sizeof(pod_art_path));
    }
    else if (c->kind == K_SHOWS)
    {
        n->kind = K_EPISODES;
        n->show = it->sort < 0 ? 0 : it->key;
        if (it->file)
            rb->strlcpy(pod_art_path, it->file, sizeof(pod_art_path));
    }
    else if (c->kind == K_ARTISTS || c->kind == K_GENRES || c->kind == K_ALBUMS)
    {
        /* an artist's albums; a genre's or an album's tracks */
        n->kind = c->kind == K_ARTISTS ? K_ALBUMS : K_TRACKS;
        cat_filters(c, c->sel, n);
    }
    else
        return;

    unsigned long t0 = NOW_US();
    if (!load_column(n))
    {
        if (!n->recent)
            return;
        reset_column(n, depth + 1);
        n->kind = K_SOON;
        soon_ctx = "Nothing played yet";
        soon_count = "Tracks you play show here";
    }
    unsigned long load_ms = (NOW_US() - t0) / 1000;
    header_for(depth + 1);
    start_level(depth + 1, "enter");
    static char what[16];
    rb->snprintf(what, sizeof(what), "enter %lums", load_ms);
    session_mark(what);
}

/* the wheel clicks on the piezo, like the hardware button does, unless
   Wheel Clicks is off */
void tick(void)
{
#if defined(HAVE_HARDWARE_CLICK) && !defined(SIMULATOR)
    if (rb->global_settings->keyclick_hardware)
        rb->piezo_button_beep(false, false);
#endif
}

static void move_sel(struct column *c, int dir)
{
    int s = c->sel;
    do
        s += dir;
    while (s >= 0 && s < c->count && row_is_header(c, s));
    if (s < 0 || s >= c->count)
        return;
    if (c->sel != s)
    {
        if (!session_on())
            session_mark("scroll");
        tick();
    }
    select_row(c, s);
}

/* ---------- context menus: building, acting ---------- */
static void menu_reset(struct column *m, struct item *buf)
{
    rb->memset(m, 0, sizeof(*m));
    m->kind = K_MENU;
    m->items = buf;
    m->close_row = -1;
    tw_set(&m->open_tw, 256);
}

static void menu_add(struct column *m, int act, const char *name)
{
    struct item *it = &m->items[m->count++];
    rb->memset(it, 0, sizeof(*it));
    it->name = name;
    it->sort = act;
}

/* what can't be undone is asked first: the menu m turns into the question,
   Cancel first and under the box, the act named under it. Cancel's
   action is MA_CANCEL, back to the list. */
static void menu_confirm(struct column *m, struct arena *ar, int act, const char *name)
{
    menu_reset(m, menu_items);
    m->ar = ar;
    menu_add(m, MA_CANCEL, "Cancel");
    menu_add(m, act, name);
    tick();
}

/* ---------- Add Tracks: checking by the row, leaving ---------- */
static const char *at_label(void)
{
    static char buf[24];
    rb->snprintf(buf, sizeof(buf), "Add %d Track%s", addt.n, addt.n == 1 ? "" : "s");
    return buf;
}

/* row k of the list at level d, which holds tracks: all of them checked,
   or none any more. Read in the next level's memory. */
static void at_group(const struct column *c, int k, int d, bool on)
{
    struct column t;
    rb->memset(&t, 0, sizeof(t));
    t.kind = K_TRACKS;
    t.ar = &arenas[d + 1];
    cat_filters(c, k, &t);
    if (!load_column(&t))
        return;
    if (!on)
    {
        for (int i = 0; i < t.count; i++)
            at_drop(at_find(t.items[i].file));
        at_pack();
        return;
    }
    for (int i = 0; i < t.count; i++)
        if (!at_add(t.items[i].file))
        {
            toast_show(TK_ERROR, TI_KIND, "Too many tracks", NULL);
            break;
        }
}

/* done: the tracks checked go to the playlist, or nowhere; the browser is
   on the playlist's tracks again */
static void addt_close(bool add)
{
    int dup = 0, n = 0;
    scene_capture();
    /* the captured nodes read the live columns and headers, which the
       playlist's state is about to take back. From the root or its exit
       menu, park the picker's in the top levels, which neither state
       touches, and point the scene there (the title is its own,
       title.d < 0): the picker leaves to the right, whole. Deeper, the
       top levels are in use: the standard way back, paired. */
    bool sym = depth <= 1;
    if (sym)
    {
        cols[MAX_LEVELS - 1] = cols[0];
        hdrs[MAX_LEVELS - 1] = hdrs[0];
        if (depth == 1)
        {
            cols[MAX_LEVELS - 2] = cols[1];
            hdrs[MAX_LEVELS - 2] = hdrs[1];
        }
        for (int i = 0; i < n_a; i++)
        {
            struct node *p = &sc_a[i];
            if (p->id == NID(ND_LIST, 0))
                p->list.col = MAX_LEVELS - 1;
            else if (p->id == NID(ND_LIST, 1))
                p->list.col = MAX_LEVELS - 2;
            else if (p->id == NID(ND_HDR, 0))
                p->hdr.d = MAX_LEVELS - 1;
            else if (p->id == NID(ND_HDR, 1))
                p->hdr.d = MAX_LEVELS - 2;
            else if (p->id == NID(ND_HDR, HDR_COUNT))
                p->hdr.d = MAX_LEVELS - 1 - p->hdr.d;
            else if (NKIND(p->id) == ND_TITLE)
                p->title.d = -1;
        }
    }
    if (add)
        n = pl_append(addt.pl, addt.n, at_file, &dup);
    addt.on = false;
    arenas[1].size += PLTRACKS_MEM;
    ui.section = H_PLAYLISTS;
    struct column *c = &cols[0], *t = &cols[1];
    reset_column(c, 0);
    c->kind = K_PLAYLISTS;
    load_column(c);
    for (int i = 0; i < c->count; i++)
        if (c->items[i].sort != PL_NEW && !rb->strcmp(c->items[i].name, addt.name))
            col_place(c, i);
    reset_column(t, 1);
    t->kind = K_PLTRACKS;
    rb->strlcpy(pl_file, addt.pl, sizeof(pl_file));
    depth = load_column(t) ? 1 : 0;
    hdr_all();
    n_playlists = pl_count();
    if (add)
        added_toast(n, dup, addt.name);
    tick();
    go(sym ? TK_ADDT_CLOSE : TK_OUT, "add tracks done");
}

/* what becomes of the tracks checked: added, looked through, or dropped */
static void addt_menu(struct column *m)
{
    menu_reset(m, menu_items);
    m->ar = &arenas[1];
    menu_add(m, MA_ADDT_OK, at_label());
    menu_add(m, MA_REVIEW, "Review Selection");
    menu_add(m, MA_ADDT_DROP, "Discard Selection");
}

/* MENU on the library: with tracks checked, what becomes of them is asked
   in a menu; MENU again goes on checking */
static void addt_leave(void)
{
    if (!addt.n)
    {
        addt_close(false);
        return;
    }
    addt_menu(&cols[1]);
    header_for(1);
    tick();
    start_level(1, "menu");
}

/* MENU on the selection reviewed: back to the menu it opened from, its
   count as the rows left it; with nothing checked any more there is
   nothing to decide, and the library comes back */
static void at_review_back(void)
{
    if (!addt.n)
    {
        start_level(0, "back");
        return;
    }
    addt_menu(&cols[1]);
    header_for(1);
    start_level(1, "back");
}

/* the lists a long SELECT opens a menu on */
static bool menu_on(enum colkind k)
{
    return k == K_ARTISTS || k == K_ALBUMS || k == K_GENRES || k == K_TRACKS
           || k == K_PLTRACKS || k == K_PLAYLISTS || k == K_EPISODES || k == K_BOOKS
           || k == K_CHAPTERS || k == K_SHOWS;
}

/* Play Next and Queue add to what plays: there has to be something */
static bool can_queue(void)
{
    return rb->audio_status() & AUDIO_STATUS_PLAY;
}

static void menu_open(void)
{
    struct column *c = &cols[depth];
    if (!c->count || depth >= MAX_LEVELS - 1)
        return;
    const struct item *it = &c->items[c->sel];
    if ((c->kind == K_PLAYLISTS && (it->sort == PL_NEW || c->pick))
        || rc_prev(c, c->sel)
        || (c->kind == K_PLTRACKS && it->sort == PT_ADD)
        || (c->kind == K_SHOWS && it->sort < 0))     /* In Progress: not a show */
        return;
    struct column *m = &cols[depth + 1];
    menu_reset(m, menu_items);
    m->ar = &arenas[depth + 1];
    if (addt.on)
    {
        /* Add Tracks: what is checked, then the way out with it */
        int ck = row_check(c, c->sel), last = at_last(depth);
        /* a row that holds part of its tracks goes both ways */
        if (ck != CK_ON)
            menu_add(m, MA_SELECT, "Select");
        if (ck != CK_OFF)
            menu_add(m, MA_DESELECT, "Deselect");
        if (c->kind == K_TRACKS)
        {
            /* a range ends on a row that is not checked, and begins on
               the track checked last, if it still is */
            if (ck != CK_ON && last >= 0 && last != c->sel
                && row_check(c, last) == CK_ON)
                menu_add(m, MA_SELTO, "Select to Here");
            menu_add(m, MA_SELALL, "Select All");
        }
        if (addt.n)
        {
            menu_add(m, MA_SEP, "");
            menu_add(m, MA_ADDT_OK, at_label());
        }
    }
    else if (c->kind == K_PLTRACKS && psel.on)
    {
        /* the rows checked: the row itself, more of them, then what the
           menu of one does */
        bool all = psel.n == c->count, on = psel_has(c->sel);
        menu_add(m, on ? MA_DESELECT : MA_SELECT, on ? "Deselect" : "Select");
        if (!on && psel.n && psel.last != c->sel && psel_has(psel.last))
            menu_add(m, MA_SELTO, "Select to Here");
        menu_add(m, all ? MA_SELNONE : MA_SELALL, all ? "Deselect All" : "Select All");
        if (psel.n)
        {
            menu_add(m, MA_SEP, "");
            if (!all)
                menu_add(m, MA_PLMOVE, "Move");
            menu_add(m, MA_PLREMOVE, "Remove from Playlist");
            menu_add(m, MA_ADDPL, "Add to Playlist");
            if (can_queue())
            {
                menu_add(m, MA_SEP, "");
                menu_add(m, MA_NEXT, "Play Next");
                menu_add(m, MA_QUEUE, "Queue");
            }
        }
    }
    else if (c->kind == K_BOOKS)
    {
        menu_add(m, MA_CHAPTERS, "Chapters");
        menu_add(m, MA_FINISHED, it->sort == EP_DONE ? "Mark Unfinished" : "Mark Finished");
    }
    else if (c->kind == K_CHAPTERS)
        menu_add(m, MA_INFO, "Chapter Info");
    else if (c->kind == K_SHOWS)
    {
        menu_add(m, MA_SHOW_PLAYED, "Mark All Played");
        menu_add(m, MA_SHOW_UNPLAYED, "Mark All Unplayed");
    }
    else
    {
        if (c->kind == K_EPISODES)
        {
            menu_add(m, MA_PLAYED, it->sort == EP_DONE ? "Mark Unplayed" : "Mark Played");
            if (can_queue())
                menu_add(m, MA_SEP, "");
        }
        if (can_queue())
        {
            menu_add(m, MA_NEXT, "Play Next");
            menu_add(m, MA_QUEUE, "Queue");
        }
        if (c->kind == K_PLAYLISTS)
        {
            if (m->count)
                menu_add(m, MA_SEP, "");
            menu_add(m, MA_ADDT, "Add Tracks");
            menu_add(m, MA_ADDPL, "Add to Playlist");
            menu_add(m, MA_RENAME, "Rename");
            if (c->count > 2)
                menu_add(m, MA_PLMOVE, "Move");     /* among two at least */
            menu_add(m, MA_DELETE, "Delete");
        }
        else if (c->kind == K_PLTRACKS)
        {
            if (m->count)
                menu_add(m, MA_SEP, "");
            menu_add(m, MA_SELECT, "Select");
            if (c->count > 1)
                menu_add(m, MA_PLMOVE, "Move");
            menu_add(m, MA_PLREMOVE, "Remove from Playlist");
            menu_add(m, MA_ADDPL, "Add to Playlist");
        }
        else if (c->kind != K_EPISODES)
            menu_add(m, MA_ADDPL, "Add to Playlist");
        if (c->kind == K_TRACKS || c->kind == K_PLTRACKS)
            menu_add(m, MA_INFO, "Track Info");
        else if (c->kind == K_ALBUMS)
            menu_add(m, MA_INFO, "Album Info");
    }
    if (!m->count)
        return;         /* nothing playing, nothing to do with an artist */
    header_for(depth + 1);
    tick();
    start_level(depth + 1, "menu");
}

/* row k's tracks after the one playing (next), or after those added
   before; how many went in */
static int menu_enqueue(const struct column *c, int k, bool next)
{
    const struct item *it = &c->items[k];
    int pos = next ? PLAYLIST_INSERT_FIRST : PLAYLIST_INSERT;
    if (c->kind == K_PLTRACKS && psel.on)
    {
        /* the rows checked, as the list orders them */
        int n = 0;
        for (int i = 0; i < c->count; i++)
            if (psel_has(i) && c->items[i].file)
                n += rb->playlist_insert_track(NULL, c->items[i].file,
                                               n ? PLAYLIST_INSERT : pos, false, false) >= 0;
        rb->playlist_sync(NULL);
        return n;
    }
    if (c->kind == K_PLAYLISTS)
    {
        static char path[MAX_PATH];
        pl_path(it, path, sizeof(path));
        return rb->playlist_insert_playlist(NULL, path, pos, false) >= 0;
    }
    if (c->kind == K_TRACKS || c->kind == K_PLTRACKS || c->kind == K_EPISODES)
        return it->file && rb->playlist_insert_track(NULL, it->file, pos, false, true) >= 0;
    /* an artist, an album, a genre: its tracks as its list orders them, in
       the arena of the level the menu holds */
    struct column t;
    rb->memset(&t, 0, sizeof(t));
    t.kind = K_TRACKS;
    t.ar = &arenas[depth];
    cat_filters(c, k, &t);
    if (!load_column(&t))
        return 0;
    int n = 0;
    for (int i = 0; i < t.count; i++)
        n += rb->playlist_insert_track(NULL, t.items[i].file, n ? PLAYLIST_INSERT : pos,
                                       false, false) >= 0;
    rb->playlist_sync(NULL);
    return n;
}

/* a book's files all played, or none: as for an episode, marks stand in
   until the database has taken the writes */
static void book_mark(const struct item *bk_it, bool done)
{
    struct tagcache_search tcs;
    struct fwalk w;
    if (!fw_begin(&w, FW_BOOK, &tcs, NULL))
        return;
    while (fw_next(&w))
    {
        if (entry_book(&tcs, tcs_buf, fn_buf, sizeof(fn_buf)) != bk_it->key)
            continue;
        int m = ep_mark_find(tcs.idx_id);
        if (m < 0)
            m = ep_nmarks++ % EP_MARKS;
        ep_marks[m].idx = tcs.idx_id;
        ep_marks[m].played = done;
        ep_write(tcs.idx_id, done);
    }
    fw_end(&w);
    toast_show(TK_DONE, TI_KIND, done ? "Marked as finished" : "Marked as unfinished", NULL);
}

/* a show's episodes all played, or none, as Mark Played does each */
static void show_mark(uint32_t key, bool played)
{
    struct tagcache_search tcs;
    struct fwalk w;
    struct mp3entry *cur = playing_id3();
    if (!fw_begin(&w, FW_EP, &tcs, NULL))
        return;
    while (fw_next(&w))
    {
        if (ep_show(&tcs, tcs_buf, sub_buf, sizeof(sub_buf)) != key)
            continue;
        int m = ep_mark_find(tcs.idx_id);
        if (m < 0)
            m = ep_nmarks++ % EP_MARKS;
        ep_marks[m].idx = tcs.idx_id;
        ep_marks[m].played = played;
        ep_write(tcs.idx_id, played);
        if (cur && !rb->strcasecmp(db_rel(cur->path), db_rel(tcs_buf)))
            rb->tagtree_mark_played(played ? tcs.idx_id : -1);
    }
    fw_end(&w);
    toast_show(TK_DONE, TI_KIND, played ? "Marked as played" : "Marked as unplayed", NULL);
    scans_owed |= OWE_POD;      /* home's panel */
}

static void menu_act(void)
{
    struct column *m = &cols[depth];
    struct column *c = &cols[depth - 1];
    int k = c->sel;
    switch (m->items[m->sel].sort)
    {
        case MA_NEXT:
        case MA_QUEUE:
        {
            bool next = m->items[m->sel].sort == MA_NEXT;
            bool sel = c->kind == K_PLTRACKS && psel.on;
            char what[24];
            int n = menu_enqueue(c, k, next);
            rb->snprintf(what, sizeof(what), "%d track%s", n, n == 1 ? "" : "s");
            if (n > 0)
                toast_show(TK_DONE, TI_KIND, next ? "Playing next" : "Queued",
                           sel ? what : c->items[k].name);
            start_level(depth - 1, "back");
            if (sel)
                psel_end();
            break;
        }
        case MA_SELECT:
        case MA_DESELECT:
        {
            /* the row checked, or not any more: a track on its own, the
               tracks a row holds, a playlist's track once Select began;
               on a playlist's track it begins the selection with it */
            bool on = m->items[m->sel].sort == MA_SELECT;
            start_level(depth - 1, "back");
            if (addt.on && c->kind == K_TRACKS)
                at_check(c, k, depth, on);
            else if (addt.on)
                at_group(c, k, depth, on);
            else if (psel.on)
                psel_set(k, on);
            else
                psel_start(k);
            tick();
            hdr_all();
            break;
        }
        case MA_SELTO:
        case MA_SELALL:
        case MA_SELNONE:
        {
            int act = m->items[m->sel].sort;
            int from = act != MA_SELTO ? 0 : addt.on ? at_last(depth - 1) : psel.last;
            int to = act != MA_SELTO ? c->count - 1 : k;
            start_level(depth - 1, "back");
            for (int i = MIN(from, to); i <= MAX(from, to); i++)
            {
                if (rc_prev(c, i))
                    continue;
                if (!addt.on)
                    psel_set(i, act != MA_SELNONE);
                else if (!at_check(c, i, depth, true))
                    break;
            }
            if (!addt.on)
                psel.last = k;
            tick();
            hdr_all();
            break;
        }
        case MA_ADDT:
            addt_open();
            break;
        case MA_ADDT_OK:
        case MA_ADDT_DROP_OK:
            addt_close(m->items[m->sel].sort == MA_ADDT_OK);
            break;
        case MA_ADDT_DROP:
            /* what is checked is lost: asked first */
            menu_confirm(m, &arenas[depth], MA_ADDT_DROP_OK, "Discard Selection");
            break;
        case MA_REVIEW:
        {
            /* the tracks checked, one level deeper: the menu stays under
               it, rebuilt on the way back */
            struct column *n = &cols[depth + 1];
            reset_column(n, depth + 1);
            n->kind = K_TRACKS;
            n->review = true;
            if (!load_review(n))
                break;
            header_for(depth + 1);
            start_level(depth + 1, "enter");
            break;
        }
        case MA_INFO:
            info_open(c, k);
            break;
        case MA_PLAYED:
            start_level(depth - 1, "back");
            ep_toggle();
            break;
        case MA_FINISHED:
        {
            bool done = c->items[k].sort != EP_DONE;
            start_level(depth - 1, "back");
            book_mark(&c->items[k], done);
            tick();
            book_reload();
            scans_owed |= OWE_BOOK;     /* home's panel */
            break;
        }
        case MA_ADDPL:
            pick_open();
            break;
        case MA_RENAME:
            pl_rename_open();
            break;
        case MA_PLMOVE:
            start_level(depth - 1, "back");
            if (c->kind == K_PLTRACKS && psel.on)
                grp_lift();
            else
                lift_start(&cols[depth], cols[depth].kind == K_PLAYLISTS, NULL);
            tick();
            break;
        case MA_DELETE:
            menu_confirm(m, &arenas[depth], MA_DELETE_OK, "Delete Playlist");
            break;
        case MA_PLREMOVE:
        {
            static char what[24];
            rb->snprintf(what, sizeof(what), "Remove %d Track%s", psel.n, psel.n == 1 ? "" : "s");
            menu_confirm(m, &arenas[depth], MA_PLREMOVE_OK,
                         psel.on ? what : "Remove from Playlist");
            break;
        }
        case MA_CANCEL:
            /* the picker's question goes back to its menu, which is the
               level it was asked on */
            if (at_exit(depth))
            {
                addt_menu(m);
                tick();
            }
            else
                start_level(depth - 1, "back");
            break;
        case MA_REBUILD_OK:
            start_level(depth - 1, "back");
            lib_rebuild();
            break;
        case MA_PLREMOVE_OK:
            pl_track_remove();
            break;
        case MA_SHOW_PLAYED:
            menu_confirm(m, &arenas[depth], MA_SHOW_PLAYED_OK, "Mark All Played");
            break;
        case MA_SHOW_UNPLAYED:
            menu_confirm(m, &arenas[depth], MA_SHOW_UNPLAYED_OK, "Mark All Unplayed");
            break;
        case MA_SHOW_PLAYED_OK:
        case MA_SHOW_UNPLAYED_OK:
        {
            bool played = m->items[m->sel].sort == MA_SHOW_PLAYED_OK;
            start_level(depth - 1, "back");
            show_mark(c->items[k].key, played);
            tick();
            load_keep(&cols[depth]);
            header_for(depth);
            break;
        }
        case MA_DELETE_OK:
            pl_delete();
            break;
        case MA_PREVQ_OK:
            /* Now Playing opens from the question on screen */
            scene_capture();
            cap_held = true;
            depth--;
            pq_play();
            cap_held = false;
            break;
        case MA_CHAPTERS:
            /* the chapters take the menu's place: the flight starts from
               the menu on screen */
            scene_capture();
            cap_held = true;
            depth--;
            enter();
            cap_held = false;
            break;
    }
}

/* ---------- Up next's menu ---------- */
static bool rating_ok(void)
{
    struct mp3entry *id3 = playing_id3();
    return id3 && id3->tagcache_idx && rb->global_settings->runtimedb && tagcache_is_usable();
}

static void qm_show(bool open)
{
    qm_from = qm_p;
    qm_t0 = NOW_US();
    ui.qm_open = open;
}

/* the menu of row k: the track playing is rated, the others removed;
   any moved, the one playing too, which plays on; the whole list
   reshuffled, playback paused after a track or an album. A book's
   chapters are its own order, not the playlist's: none removed, moved
   or reshuffled, their info a chapter's. */
static void qm_open_for(int k)
{
    qm_k = k;
    menu_reset(&qmcol, qm_items);
    if (q_book)
    {
        if (rating_ok() && k == book_live_at(&bcol, playing_id3()))
            menu_add(&qmcol, MA_RATING, "Rating");
    }
    else if (k == rb->playlist_get_display_index() - 1)
    {
        if (rating_ok())
            menu_add(&qmcol, MA_RATING, "Rating");
    }
    else
        menu_add(&qmcol, MA_REMOVE, "Remove");
    if (!q_book && qcol.count > 1)
        menu_add(&qmcol, MA_MOVE, "Move");
    /* into a playlist there is: they are listed in the last level's
       memory, which only a menu of the browser's fourth list has */
    if (!q_book && k < qcol.count && qcol.items[k].file && !is_episode(qcol.items[k].file)
        && depth < MAX_LEVELS - 1 && pl_count())
        menu_add(&qmcol, MA_QADDPL, "Add to Playlist");
    if (k < qcol.count && qcol.items[k].file)
        menu_add(&qmcol, MA_INFO, q_book ? "Chapter Info" : "Track Info");
    /* an episode, played or not, as from its show */
    qm_ep = !q_book && k < qcol.count ? ep_lookup(qcol.items[k].file, &qm_ep_done) : -1;
    if (qm_ep >= 0)
        menu_add(&qmcol, MA_PLAYED, qm_ep_done ? "Mark Unplayed" : "Mark Played");
    if (qmcol.count)
        menu_add(&qmcol, MA_SEP, "");
    if (!q_book)
        menu_add(&qmcol, MA_RESHUFFLE, "Reshuffle");
    menu_add(&qmcol, MA_SAVEPL, "Save as Playlist");
    menu_add(&qmcol, MA_PAUSE, "Pause After");
    tick();
    qm_show(true);
}

/* the queue read again, the menu gone at once: its rows changed under it */
static void qm_after(int sel)
{
    qm_reset();
    if (!queue_load(sel))
        queue_show(false);
}

static const char *qm_file(int i)
{
    (void)i;
    return qcol.items[qm_k].file;
}

static void qm_act(void)
{
    int idx = (q_first + qm_k) % MAX(q_amount, 1);
    switch (qmcol.items[qmcol.sel].sort)
    {
        case MA_QADDPL:
        {
            /* the menu turns into the playlists */
            struct column pc;
            rb->memset(&pc, 0, sizeof(pc));
            pc.ar = &arenas[MAX_LEVELS - 1];
            if (!pl_rows(&pc))
                break;
            menu_reset(&qmcol, pc.items);
            qmcol.count = pc.count;
            for (int i = 0; i < pc.count; i++)
                pc.items[i].sort = MA_QADDTO;
            tick();
            break;
        }
        case MA_QADDTO:
        {
            char path[MAX_PATH];
            const struct item *pl = &qmcol.items[qmcol.sel];
            int dup;
            pl_path(pl, path, sizeof(path));
            int n = pl_append(path, 1, qm_file, &dup);
            added_toast(n, dup, pl->name);
            qm_show(false);
            pl_sync(path, NULL);
            break;
        }
        case MA_REMOVE:
            /* the queue is what plays: dropping a track from it is asked
               first, as everything that can't be undone is */
            menu_reset(&qmcol, qm_items);
            menu_add(&qmcol, MA_CANCEL, "Cancel");
            menu_add(&qmcol, MA_REMOVE_OK, "Remove");
            tick();
            break;
        case MA_CANCEL:
            qm_show(false);
            tick();
            break;
        case MA_REMOVE_OK:
            playlist_delete(NULL, idx);
            tick();
            qm_after(MIN(qm_k, rb->playlist_amount() - 1));
            break;
        case MA_MOVE:
            qm_show(false);
            select_row(&qcol, qm_k);
            lift_start(&qcol, 0, queue_fill);
            tick();
            break;
        case MA_INFO:
            info_open(&qcol, qm_k);
            break;
        case MA_PLAYED:
            /* the lists under the sheet follow with the panel's walk */
            ep_set(qm_ep, qcol.items[qm_k].file, !qm_ep_done);
            qm_show(false);
            break;
        case MA_SAVEPL:
            /* the menu stays under the keyboard, gone once saved */
            kb_open("Save as Playlist", pl_new_name(NULL), true, q_save_done);
            break;
        case MA_RESHUFFLE:
            playlist_randomise(NULL, *rb->current_tick, true);
            toast_show(TK_DONE, TI_KIND, "Up next reshuffled", NULL);
            tick();
            qm_after(-1);
            break;
        case MA_PAUSE:
            audio_set_pause_after((audio_get_pause_after() + 1) % PAUSE_AFTER_NUM_MODES);
            tick();
            break;
        case MA_RATING:
        {
            struct mp3entry *id3 = playing_id3();
            if (!ui.rate_edit)
                rate_v = id3 ? clampi(id3->rating, 0, 10) : 0;
            else if (id3 && id3->tagcache_idx)
            {
                id3->rating = rate_v;
                rb->tagcache_update_numeric(id3->tagcache_idx - 1, tag_rating, rate_v);
            }
            ui.rate_edit = !ui.rate_edit;
            tick();
            break;
        }
    }
}

/* Up next's lifted row dropped: the playlist moves it there, or nothing
   moves; the list read again either way */
static void q_drop(bool keep)
{
    int to = qcol.sel, from = lift.from;
    lift_drop(keep);
    if (keep && to != from)
        playlist_move(NULL, (q_first + from) % q_amount, (q_first + to) % q_amount);
    tick();
    qm_after(keep ? to : from);
}

/* a switch flips, a value steps to the next, both applied and saved at
   once; a slider takes the wheel until the next press */
static void panel_select(void)
{
    struct column *c = &cols[depth];
    int k = c->sel;
    const struct prow *p = &c->ps->rows[k];
    const struct settings_list *s = c->ps->set[k];
    if (p->kind == P_PANEL)
    {
        if (depth >= MAX_LEVELS - 1)
            return;
        struct column *n = &cols[depth + 1];
        reset_column(n, depth + 1);
#if BATTERY_CAPACITY_INC > 0
        if (p->off == PANEL_BATTERY)
        {
            big_batt = rb->global_settings->battery_capacity != BATTERY_CAPACITY_DEFAULT;
            panel_open(n, battery_rows, ARRAYLEN(battery_rows), &pst[1]);
        }
        else
#endif
            panel_open(n, fx_rows, ARRAYLEN(fx_rows), &pst[1]);
        header_for(depth + 1);
        start_level(depth + 1, "enter");
        return;
    }
    if (p->kind == P_ACTION && p->off == ACT_UPDATE)
    {
        /* one at a time; nothing to scan against without a database,
           which builds itself when there is none */
        struct tagcache_stat *st = rb->tagcache_get_stat();
        if (!st->ready || st->updating)
            return;
        lib_asked = true;
        lib_scans = st->scans;
        tagcache_update();
        tick();
        return;
    }
    if (p->kind == P_ACTION)    /* ACT_REBUILD: asked first */
    {
        if (depth >= MAX_LEVELS - 1)
            return;
        struct column *m = &cols[depth + 1];
        menu_reset(m, menu_items);
        m->ar = &arenas[depth + 1];
        menu_add(m, MA_CANCEL, "Cancel");
        menu_add(m, MA_REBUILD_OK, "Rebuild Library");
        header_for(depth + 1);
        tick();
        start_level(depth + 1, "menu");
        return;
    }
    if (p->kind == P_LINK && p->lang == LANG_TIME_MENU)
    {
        clk_enter();
        return;
    }
    if (p->kind == P_INFO && p->off == INFO_STORAGE)
    {
        stor_enter();
        return;
    }
    if (p->kind == P_LINK && p->lang == LANG_EQUALIZER)
    {
        eq_enter();
        return;
    }
    if (p->kind == P_LINK && p->lang == LANG_LANGUAGE)
    {
        langs_open();
        return;
    }
    if (p->kind == P_LINK && p->lang == LANG_LEGAL_NOTICES)
    {
        legal_open();
        return;
    }
    if (!s)
        return;
    if (row_slides(p, s))
    {
        ui.editing = !ui.editing;
        tw_go(&tw_edit, ui.editing ? 256 : 0, NOW_US(), T_EDIT);
        if (!ui.editing)
            rb->settings_save();
        session_end();
        session_mark(ui.editing ? "edit open" : "edit close");
        return;
    }
    if (set_is(s, F_BOOL_SETTING))
    {
        bool *b = s->setting;
        *b = !*b;
        if (s->bool_setting->option_callback)
            s->bool_setting->option_callback(*b);
    }
    else
        rb->option_select_next_val(s, false, true);
    rb->settings_save();
    pal_apply();
    load_fonts();
    if (s->setting == &rb->global_settings->shell_appearance
        || s->setting == &rb->global_settings->shell_theme
#if BATTERY_CAPACITY_INC > 0
        || s->setting == &big_batt
#endif
        )
    {
        /* rows come and go below it: the row stays where it is */
        struct column keep = *c;
        panel_open(c, c->ps->src, c->ps->nsrc, c->ps);
        c->sel = keep.sel;
        c->pos = keep.pos;
        c->open_row = keep.open_row;
        c->open_tw = keep.open_tw;
        c->close_row = keep.close_row;
        c->close_tw = keep.close_tw;
    }
    session_mark("setting");
}

void home_refresh(void);

void np_toggle(bool open)
{
    if (ui.np_open == open)
        return;
    /* the level underneath shows the cover, as a cover of its own or in
       the selected row's thumbnail: closing is the opening flight played
       backwards, with no sheet. Otherwise the sheet slides down and
       wipes the cover on its way. */
    ui.art_fly = art_fly_ok();
    bool fly = !open && !ui.home_on && (art_at(depth) || ui.art_fly);
    ui.art_rides = !open && !fly;
    /* the capture blends the transition under way: it comes before go() */
    scene_capture();
    if (fly)
    {
        /* no sheet on the way back: the cover flies alone */
        int s = scene_find(sc_a, n_a, NID(ND_SHEET, 0));
        if (s >= 0)
        {
            rb->memmove(&sc_a[s], &sc_a[s + 1], (n_a - s - 1) * sizeof(sc_a[0]));
            n_a--;
        }
        go(TK_UNPLAY, "np fly back");
    }
    ui.np_open = open;
    ui.np_quick = false;
    seek_cancel();
    ui.q_open = false;
    qm_reset();
    vol_shown = false;
    if (!fly)
        go(open ? TK_NP_OPEN : TK_NP_CLOSE, open ? "np open" : "np close");
    if (!open && ui.home_on)
        home_refresh();     /* playback may have stopped meanwhile */
    if (!open)
        book_live();        /* a chapter may have been skipped to */
}

static void qs_toggle(bool open)
{
    if (ui.qs_open == open)
        return;
    scene_capture();
    ui.qs_open = open;
    if (open)
    {
        ui.qs_sel = ui.qs_page = 0;
        seek_cancel();      /* the wheel is the cells' now */
    }
    go(open ? TK_QS_OPEN : TK_QS_CLOSE, open ? "qs open" : "qs close");
}

/* from Light and Sleep to Audio Effects, and back with MENU to the cell
   that opened it: the band grows or shrinks to its page */
void qs_page_go(int page)
{
    scene_capture();
    ui.qs_page = page;
    ui.qs_sel = page ? 0 : qs_cells() - 1;
    go(TK_QS_OPEN, page ? "qs effects" : "qs back");
}

/* the quick screen's Equalizer: the view Sound's opens, over whatever was
   under the quick screen; it comes back to the quick screen as it closes */
void qs_eq(void)
{
    if (ui.view == V_EQ)
    {
        qs_toggle(false);       /* the view is under it already */
        return;
    }
    scene_capture();
    /* Up next draws over any view: off while it shows */
    bool np = ui.np_open, q = ui.q_open, home = ui.home_on;
    int view = ui.view;
    ui.qs_open = ui.np_open = ui.q_open = ui.home_on = false;
    eq_enter_from_qs(np, q, home, view);
    /* Up next and the quick screen cannot fade: the view pushes the
       whole screen out to the left, edge to edge, as Track Info does */
    ui.view_push = true;
}

/* an effect being set: heard at once */
bool effects_shown(void)
{
    if (ui.view == V_EQ || (ui.qs_open && ui.qs_page))
        return true;
    const struct column *c = &cols[depth];
    return !ui.np_open && !ui.home_on && !ui.view && c->kind == K_PANEL && c->ps == &pst[1]
           && pst[1].src == fx_rows;
}

/* ---------- home ---------- */
/* the track a resume would start, for its cover: loading the saved
   playlist does not start playback */
static uint32_t resume_crc = ~0u;
void resume_find(void)
{
    struct system_status *gs = rb->global_status;
    if (gs->resume_index < 0)
    {
        resume_ok = false;
        return;
    }
    if (resume_ok && gs->resume_crc32 == resume_crc)
        return;
    unsigned long t0 = NOW_US();
    resume_ok = false;
    struct playlist_track_info info;
    bool have = (rb->playlist_amount() > 0 || rb->playlist_resume() != -1)
                && rb->playlist_get_track_info(NULL, gs->resume_index, &info) >= 0;
    unsigned long t1 = NOW_US();
    if (t1 - t0 > resume_us[0])
        resume_us[0] = t1 - t0;
    if (have)
    {
        rb->strlcpy(resume_path, info.filename, sizeof(resume_path));
        resume_key = resume_show = 0;
        rb->memset(&resume_id3, 0, sizeof(resume_id3));
        int fd = rb->open(resume_path, O_RDONLY);
        if (fd >= 0)
        {
            if (rb->get_metadata(&resume_id3, fd, resume_path))
                track_cover(&resume_id3, &resume_key, &resume_show);
            rb->close(fd);
        }
        resume_crc = gs->resume_crc32;
        resume_ok = true;
    }
    if (NOW_US() - t1 > resume_us[1])
        resume_us[1] = NOW_US() - t1;
    home_us[2] = NOW_US() - t0;
}

/* Now Playing opens over whatever shows it: while something plays, and
   also when a playlist can be resumed, the resume starting once the
   screen is open */
static void np_resume_open(void)
{
    if (!playing_id3())
    {
        /* resume_find reads the card and would freeze the press: the
           start after the transition runs it and reports a failure */
        if (!resume_ok && rb->global_status->resume_index < 0)
            return;
        resume_pending = true;
    }
    np_toggle(true);
}

/* the menu's rows: Now Playing while something plays, Resume when a
   playlist can be resumed, neither otherwise. The selection stays on its
   entry. */
void home_refresh(void)
{
    int cur = hcol.count ? home_ent[hcol.sel] : H_NP;
    bool playing = playing_id3() != NULL;
    if (!playing)
        resume_find();
    int n = 0, s = 0;
    for (int e = 0; e < H_COUNT; e++)
    {
        if (e == H_NP && !playing && !resume_ok)
            continue;
        if (e == cur)
            s = n;
        home_ent[n] = e;
        home_items[n].name = e == H_NP && !playing ? "Resume" : home_names[e];
        n++;
    }
    hcol.kind = K_HOME;
    hcol.items = home_items;
    hcol.count = n;
    if (s != hcol.sel || !hcol.count)
    {
        hcol.sel = hcol.open_row = s;
        hcol.pos = s * 256;
        tw_set(&hcol.open_tw, 256);
        hcol.close_row = -1;
    }
}

/* Podcasts' or Audiobooks' list in c, or what stands in for it: the
   database at work (the list opens once it is done), or none there */
void section_list(struct column *c, int e)
{
    c->kind = e == H_PODCASTS ? K_SHOWS : K_BOOKS;
    soon_db = false;
    if (load_column(c))
        return;
    reset_column(c, 0);
    c->kind = K_SOON;
    if (db_pending())
    {
        soon_db = true;
        soon_ctx = e == H_PODCASTS ? "All shows" : "All books";
        soon_count = "";
    }
    else if (e == H_PODCASTS)
    {
        soon_ctx = "No podcasts";
        soon_count = "Episodes go in /Podcasts";
    }
    else
    {
        /* files there that the database has not taken in */
        bool files = false;
        DIR *dir = rb->opendir("/Audiobooks");
        if (dir)
        {
            struct dirent *de;
            while (!files && (de = rb->readdir(dir)))
                files = de->d_name[0] != '.';
            rb->closedir(dir);
        }
        soon_ctx = files ? "Not in the library yet" : "No audiobooks";
        soon_count = !files ? "Books go in /Audiobooks"
                   : rb->global_settings->tagcache_autoupdate ? "Added at the next restart"
                   : "Turn on Auto Update in Settings";
    }
}

/* SELECT on home: Now Playing opens over it (a resume starts once it has
   opened); a section takes the screen, its title growing
   out of the entry */
static void home_select(void)
{
    int e = home_ent[hcol.sel];
    if (e == H_NP)
    {
        np_resume_open();
        return;
    }
    /* the panel already says all there is: nothing to open */
    if ((e == H_PODCASTS && !pod.any && pod_known)
        || (e == H_BOOKS && !bk.count && bk_known))
        return;
    struct column *c = &cols[0];
    reset_column(c, 0);
    soon_db = false;
    psel.on = false;
    if (addt.on)
    {
        /* left without its menu, by USB: level 1 has its memory back */
        addt.on = false;
        arenas[1].size += PLTRACKS_MEM;
    }
    if (e == H_MUSIC)
    {
        c->kind = K_ROOT;
        c->items = root_items;
        c->count = ARRAYLEN(root_items);
    }
    else if (e == H_SETTINGS)
    {
        c->kind = K_SETS;
        c->items = pcat_items;
        c->count = NPCATS;
    }
    else if (e == H_PODCASTS || e == H_BOOKS)
        section_list(c, e);
    else if (e == H_PLAYLISTS)
    {
        c->kind = K_PLAYLISTS;
        if (load_column(c) && c->count > 1)
            col_place(c, 1);    /* the first playlist, New Playlist above it */
        else if (!c->count)
        {
            static char where[MAX_PATH + 16];
            rb->snprintf(where, sizeof(where), "Playlists go in %s", pl_dir());
            reset_column(c, 0);
            c->kind = K_SOON;
            soon_ctx = "No playlists";
            soon_count = where;
        }
    }
    scene_capture();
    ui.section = e;
    ui.home_on = false;
    depth = 0;
    header_for(0);
    go(TK_HOME_OPEN, "home open");
}

static void home_back(void)
{
    scene_capture();
    ui.home_on = true;
    home_refresh();
    go(TK_HOME_BACK, "home back");
}

static void np_volume(int dir)
{
    int v = rb->global_status->volume + dir;
    v = clampi(v, rb->sound_min(SOUND_VOLUME),
               MIN(rb->sound_max(SOUND_VOLUME), rb->global_settings->volume_limit));
    rb->global_status->volume = v;
    rb->sound_set(SOUND_VOLUME, v);
    if (!vol_shown || vol_vis() == 0)
        session_mark("volume");
    vol_shown = true;
    vol_env.t0 = NOW_US();
}


static void seek_start(void)
{
    struct mp3entry *id3 = playing_id3();
    if (!id3 || !id3->length)
        return;
    ui.seek_on = true;
    ui.seek_ms = id3->elapsed;
    ui.seek_t0 = NOW_US();
    session_mark("seek");
}

static void seek_by(long ms)
{
    struct mp3entry *id3 = playing_id3();
    if (!id3)
    {
        ui.seek_on = false;
        return;
    }
    ui.seek_ms = MAX(0, MIN(ui.seek_ms + ms, (long)id3->length - 1));
    ui.seek_t0 = NOW_US();
}

/* Seeking follows the wheel's angle itself, read every frame (the wheel's
   events come four clicks at a time, and drop while a frame draws). A
   click, 1/96 of a turn, is worth a 400th of the track or chapter turned
   slowly (a quarter a turn, a quarter second at least), up to 8 times that
   turned two turns a second: the speed, smoothed over about 100 ms, sets
   the gain, which grows with its square so a slow turn stays precise. */
#ifdef HAVE_WHEEL_POSITION
#define SEEK_V_FULL 192     /* clicks a second at full gain: 2 turns */
static int seek_wpos = -1;
static unsigned long seek_wus;  /* when seek_wpos was read */
static int seek_v;              /* clicks a second, smoothed */
void seek_wheel(void)
{
    unsigned long now = NOW_US();
    int w = ui.seek_on ? rb->wheel_status() : -1;
    if (w < 0 || seek_wpos < 0)
        seek_v = 0;             /* touched again: from slow */
    else
    {
        int d = w - seek_wpos;
        if (d < -48) d += 96;
        else if (d > 48) d -= 96;
        long dt = (long)MAX(now - seek_wus, 1000ul);
        int v = (int)MIN((long)(d < 0 ? -d : d) * 1000000L / dt, 2000L);
        int k = (int)MIN(dt * 256 / (100000L + dt), 256L);
        seek_v += (v - seek_v) * k / 256;
        if (d)
        {
            struct mp3entry *id3 = playing_id3();
            const struct item *fc = file_chapter(id3, ui.seek_ms);
            long span = fc ? fc->len : id3 ? (long)id3->length : 0;
            long step = MAX(250L, span / 400);
            long f = MIN((long)seek_v, (long)SEEK_V_FULL) * 256 / SEEK_V_FULL;
            long gain = 256 + 7 * (f * f / 256);            /* 1 to 8, in 256ths */
            seek_by(d * (step * gain / 256));
        }
    }
    seek_wpos = w;
    seek_wus = now;
}
#endif

/* PREV / NEXT held: the playhead winds every frame, by the time the frame
   took, at a speed that grows the longer it is held: a 40th of the track
   or chapter a second at first (8 s at least), four times that after 3 s,
   so a two-hour book takes about 12 s end to end and a song 8 */
#define T_WIND_RAMP 3000000ul   /* us to full speed */
void seek_wind(void)
{
    if (!ui.seek_on || !ui.seek_hold)
        return;
    unsigned long now = NOW_US();
    struct mp3entry *id3 = playing_id3();
    const struct item *fc = file_chapter(id3, ui.seek_ms);
    long span = fc ? fc->len : id3 ? (long)id3->length : 0;
    int ramp = (int)(MIN(now - ui.seek_wind_t0, T_WIND_RAMP) / (T_WIND_RAMP / 256));
    long rate = MAX(8000L, span / 40);              /* ms a second */
    rate += 3 * (rate / 256) * ramp;
    long dt = (long)MIN((now - ui.seek_wind_at) / 1000, 100ul);    /* ms, a stall's capped */
    long ms = rate * dt / 1000;
    if (ms)
    {
        seek_by(ui.seek_hold * ms);
        ui.seek_wind_at = now;
    }
}

void seek_apply(void)
{
    if (ui.seek_on && playing_id3())
    {
        rb->audio_pre_ff_rewind();
        rb->audio_ff_rewind(ui.seek_ms);
    }
    ui.seek_on = false;
    ui.seek_hold = 0;
}

/* previous / next in a file of chapters: the chapter's start, or the one
   before it in its first seconds; the file's edges are the track's.
   False when the track skips. */
static bool chapter_skip(int dir)
{
    struct mp3entry *cur = playing_id3();
    long el = cur ? (long)cur->elapsed : 0;
    int k = chapter_at(&bcol, cur, el);
    if (k < 0 || bcol.items[k].seek < 0)
        return false;
    if (dir > 0)
    {
        if (++k >= bcol.count)
            return false;
    }
    else if (el - bcol.items[k].seek < SKIP_THRESH)
    {
        if (k == 0)
            return false;
        k--;
    }
    rb->audio_pre_ff_rewind();
    rb->audio_ff_rewind(bcol.items[k].seek);
    return true;
}

/* SELECT, tapped, in Now Playing */
static void np_select(void)
{
    if (ui.q_open)
        queue_play();
    else if (ui.np_quick)
    {
        if (ui.np_chip < np_nchips())      /* the track may have changed */
            np_chip_at(ui.np_chip)->act(np_chip_at(ui.np_chip)->arg);
        else
            ui.np_chip = np_nchips() - 1;
    }
    else if (ui.seek_on)
        seek_apply();
    else
        seek_start();
}
/* ---------- input ---------- */

/* what the system says, whatever is on screen: the views keep the
   buttons, never these */
static void handle_event(long b)
{
    /* the USB screen runs in there, the disk away from the cache, and
       returns once unplugged */
    if (b == SYS_USB_CONNECTED)
    {
        art_exit();
        charge_toast_at = 0;    /* a host: the USB screen says it */
        launch_cancel();        /* its list will not be there after */
    }
    if (b == SYS_CHARGER_CONNECTED)
        charge_toast_at = *rb->current_tick + HZ;
    /* turned off while it charges: it stays up, on the charging screen;
       the core's power-off timer stopped */
    if (b == SYS_POWEROFF && rb->charger_inserted())
    {
        cancel_shutdown();
        charge_go = quit = true;
        return;
    }
#ifdef HAVE_HEADPHONE_DETECTION
    /* the core pauses what plays when they go */
    if (b == SYS_PHONE_UNPLUGGED && rb->audio_status() == AUDIO_STATUS_PLAY)
        toast_show(TK_INFO, TI_PHONES, "Headphones unplugged", "Playback paused");
#endif
    /* the frame log, while the disk is still ours: read once plugged in */
    if (b == SYS_USB_CONNECTED)
        write_log();
    if (rb->default_event_handler(b) == SYS_USB_CONNECTED)
        usb_back = quit = true;
}

void handle(long b)
{
    if (b & SYS_EVENT)
    {
        handle_event(b);
        return;
    }
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rep = b & BUTTON_REPEAT, rel = b & BUTTON_REL;
    bool np = ui.np_open;

    if (kb_swallow(base, rel, rep))
        return;
    if (ui.view == V_KB && kb_handle(b))
        return;
    if (lift.c && lift.c != &qcol && pl_move_handle(b))
        return;
    if (ui.view == V_CLOCK && !np && !ui.qs_open && clk_handle(b))
        return;
    if (ui.view == V_STORAGE && !np && !ui.qs_open && stor_handle(b))
        return;
    if (ui.view == V_EQ && !np && !ui.qs_open && eq_handle(b))
        return;
    /* over Up next, the info keeps the keys but the quick screen's */
    if (ui.view == V_INFO && !ui.qs_open
        && (info_handle(b)
            || (np && (b & ~(BUTTON_REPEAT | BUTTON_REL)) != BUTTON_MENU)))
        return;
    if (ui.view == V_LEGAL && !np && !ui.qs_open && legal_handle(b))
        return;
    if (base == BUTTON_SCROLL_FWD || base == BUTTON_SCROLL_BACK)
    {
        if (rel)
            return;
        int dir = base == BUTTON_SCROLL_FWD ? 1 : -1;
        int fast = wheel_notches();
        if (ui.qs_open)
        {
            const struct qs_btn *qb = qs_btn_at(MIN(ui.qs_sel, qs_cells() - 1));
            if (qb->step)
                qb->step(qb->arg, dir * fast);
        }
        else if (np && ui.q_open && lift.c == &qcol)
            lift_step(dir);
        else if (np && ui.q_open && ui.rate_edit)
        {
            int v = clampi(rate_v + dir, 0, 10);
            if (v != rate_v)
                tick();
            rate_v = v;
        }
        else if (np && ui.q_open && ui.qm_open)
            move_sel(&qmcol, dir);
        else if (np && ui.q_open)
            move_sel(&qcol, dir);
        else if (np && ui.np_quick)
        {
            /* the wheel sets the value, as on the quick screens */
            const struct qs_btn *qb = np_chip_at(MIN(ui.np_chip, np_nchips() - 1));
            if (qb->step)
                qb->step(qb->arg, dir * fast);
        }
        else if (np && ui.seek_on)
        {
#ifdef HAVE_WHEEL_POSITION
            if (rb->wheel_status() >= 0)
                return;     /* seek_wheel follows the turn itself */
#endif
            /* a hundredth of the track, or of the chapter of a file, a
               notch; turned fast, up to a tenth an event */
            struct mp3entry *id3 = playing_id3();
            const struct item *fc = file_chapter(id3, ui.seek_ms);
            long span = fc ? fc->len : id3 ? (long)id3->length : 0;
            long step = MAX(1000L, span / 100);
            seek_by(dir * MIN(step * fast, MAX(step, span / 10)));
        }
        else if (np)
            np_volume(dir);
        else if (ui.home_on)
            move_sel(&hcol, dir);
        else if (ui.editing)
        {
            setting_step(cols[depth].ps->set[cols[depth].sel], dir, fast);
            pal_apply();    /* auto's hours */
        }
        else
            move_sel(&cols[depth], dir);
        return;
    }

    switch (base)
    {
        case BUTTON_MENU:
            /* held, anywhere: the quick screen */
            if (rep && !menu_long)
            {
                menu_long = true;
                qs_toggle(!ui.qs_open);
                break;
            }
            if (!rel)
                break;
            if (menu_long)
                menu_long = false;
            else if (ui.qs_open && ui.qs_page) qs_page_go(0);
            else if (ui.qs_open) qs_toggle(false);
            else if (np)
            {
                if (ui.q_open && lift.c == &qcol) q_drop(false);
                else if (ui.q_open && ui.rate_edit) ui.rate_edit = false;
                else if (ui.q_open && ui.qm_open) qm_show(false);
                else if (ui.q_open) queue_show(false);
                else if (ui.np_quick) ui.np_quick = false;
                else if (ui.seek_on) ui.seek_on = false;      /* cancel: playback never moved */
                else np_toggle(false);
            }
            else if (ui.editing) panel_select();
            else if (ui.home_on) np_resume_open();
            else if (psel.on && cols[depth].kind == K_PLTRACKS)
            {
                /* Select ends, the list stays */
                psel_end();
                tick();
            }
            else if (addt.on && cols[depth].review) at_review_back();
            else if (depth > 0) start_level(depth - 1, "back");
            else if (addt.on) addt_leave();
            else home_back();
            break;
        case BUTTON_SELECT:
            if (ui.qs_open)
            {
                /* the wheel sets a value, PREV/NEXT move the focus: the
                   click acts. Audio Effects opens its page, the Equalizer
                   its view, Sleep and a setting step to their next value;
                   Light only follows the wheel */
                if (!rel)
                    break;
                ui.qs_sel = MIN(ui.qs_sel, qs_cells() - 1);   /* playback may have stopped */
                const struct qs_btn *qb = qs_btn_at(ui.qs_sel);
                if (qb->act)
                    qb->act(qb->arg);
                break;
            }
            if (np && ui.q_open && (ui.qm_open || lift.c == &qcol))
            {
                /* the menu's row acts, the lifted row drops, at once */
                if (rel)
                    sel_long = false;
                else if (!rep && !sel_long)
                {
                    if (lift.c == &qcol) q_drop(true);
                    else qm_act();
                    sel_long = true;    /* the release belongs to this press */
                }
                break;
            }
            if (np)
            {
                /* tap: lookup (or the chip / queue row); hold: the chips,
                   on an Up next row its menu */
                if (rep && !sel_long)
                {
                    sel_long = true;
                    if (ui.q_open)
                        qm_open_for(qcol.sel);
                    else
                    {
                        seek_cancel();
                        ui.np_quick = !ui.np_quick;
                        ui.np_chip = 0;
                    }
                }
                else if (rel)
                {
                    if (!sel_long)
                        np_select();
                    sel_long = false;
                }
                break;
            }
            /* a row with a menu acts on release: held, its menu opens. A
               book goes on where it was left. */
            if (!ui.home_on && menu_on(cols[depth].kind))
            {
                bool book = cols[depth].kind == K_BOOKS;
                if (!rel && !rep)
                    ep_press = true;
                else if (rep && ep_press && !sel_long)
                {
                    sel_long = true;
                    menu_open();
                }
                else if (rel)
                {
                    if (ep_press && !sel_long)
                    {
                        if (book) book_resume();
                        else enter();
                    }
                    ep_press = sel_long = false;
                }
                break;
            }
            if (rel)
                sel_long = ep_press = false;    /* a mark may have left the episodes */
            if (rel || rep)
                break;
            if (ui.home_on)
                home_select();
            else if (cols[depth].kind == K_PANEL)
                panel_select();
            else if (cols[depth].kind == K_MENU)
                menu_act();
            else
                enter();
            if (ui.np_open)
                sel_long = true;    /* the release belongs to this press */
            break;
        case BUTTON_PLAY:
            /* nothing loaded (after a restart, at a playlist's end): a
               press starts where playback stopped, as Home's Resume does,
               once the next frame is out. Held, PLAY only shows Now
               Playing, as everywhere else: the resume waits there, paused,
               for a press. */
            if (rep && !play_long)
            {
                play_long = true;
                if (!playing_id3() && !resume_pending)
                    resume_scan = true;
                if (!np) np_toggle(true);
                else if (playing_id3()) queue_show(!ui.q_open);
            }
            else if (rel)
            {
                if (!play_long && (rb->audio_status() & AUDIO_STATUS_PLAY))
                {
                    if (rb->audio_status() & AUDIO_STATUS_PAUSE) rb->audio_resume();
                    else rb->audio_pause();
                }
                else if (!play_long && !resume_pending)
                    resume_pending = resume_ok
                                     || rb->global_status->resume_index >= 0;
                play_long = false;
            }
            break;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
        {
            if (ui.qs_open)
            {
                if (rel)    /* round the cells, the last one next to the first */
                    ui.qs_sel = (ui.qs_sel + (base == BUTTON_RIGHT ? 1 : qs_cells() - 1))
                             % qs_cells();
                break;
            }
            if (np && !ui.q_open && ui.np_quick)
            {
                if (rel)
                    ui.np_chip = (ui.np_chip + (base == BUTTON_RIGHT ? 1 : np_nchips() - 1))
                              % np_nchips();
                break;
            }
            /* tap: previous / next track; hold: wind, jumping on release */
            int dir = base == BUTTON_RIGHT ? 1 : -1;
            if (!np || ui.q_open || !playing_id3())
                break;
            if (rep)
            {
                if (!ui.seek_hold)
                {
                    seek_start();
                    if (!ui.seek_on)
                        break;
                    ui.seek_hold = dir;
                    ui.seek_wind_t0 = ui.seek_wind_at = NOW_US();
                }
                /* seek_wind moves it, every frame */
            }
            else if (rel)
            {
                if (ui.seek_hold)
                    seek_apply();
                else
                {
                    ui.seek_on = false;
                    if (!chapter_skip(dir))
                    {
                        if (dir > 0) rb->audio_next();
                        else rb->audio_prev();
                    }
                }
            }
            break;
        }
        default:
            handle_event(b);
            break;
    }
}
