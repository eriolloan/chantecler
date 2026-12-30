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

/* Up next: the queue as rows -- the playlist the core is playing, named
   a block at a time, or a book's chapters standing in for it while one
   plays. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/launch.h"
#include "shell/art.h"
#include "shell/drive.h"
#include "shell/loaders.h"
#include "shell/playlists.h"
#include "shell/stats.h"
#include "shell/widgets.h"
#include "shell/queue.h"

/* ---------- the queue ---------- */
/* the queue, over Now Playing */
struct column qcol;
struct arena qarena;
int q_first, q_amount;
/* A queue of more tracks than there is room for rows (a playlist of
   3 015, 1 958 rows on the device): the rows are a window on it, q_base
   tracks in, set around the track playing when Up next opens and kept
   while it is read again for one of its rows. Row k is still the track
   q_first + k, q_first counting the window in. Before, the rows were
   the queue's first: a track past them opened Up next on its last row,
   under another track's name, nothing after it. The window does not
   follow the wheel: what is further than half of it from the track
   playing is out of reach until Up next opens again. */
static int q_base;
/* Queue rows are named by the main loop, a few a pass (queue_step), and
   not by the frame that first shows them. A row's file is the playlist's
   to give, and the playlist reads its own file for every track whose
   place in the directory cache the core has not resolved yet: it does
   that in the background, from a few seconds after a queue starts, and
   only once that cache is built. Thirty-two such reads from one frame,
   behind a boot's own traffic on the drive, held the screen 0.66 s
   (measured on device). So a pass reads rows until its budget is spent,
   one at least; none from the drive while it is down, the loader being
   asked to wake it. A row not read yet shows empty.

   What shows is read first, then the rows around the selection, where
   the wheel is heading: at rest every row within reach is named before
   it is on screen.

   A row's title, artist and cover are the database's, looked up by path
   in its RAM copy as the row is read. A path the copy does not hold as
   written may be there in another case, which only a pass over every
   path tells (db_pass): made once the list is at rest. While the copy
   is on its way a row stands under its file's name, and is looked up
   when the copy is in. Where there is no copy to wait for (the setting
   off, no room for it), that pass is the only way and reads the drive:
   at rest as well, and never the drive down.

   A full arena lets the names made so far go; they are made again as
   above, unless a row is lifted and the rows are not in the playlist's
   order. */
#define Q_REACH     32                  /* rows named around a centre */
#define Q_ROW_STR   (MAX_PATH + 256)    /* a row's file, title and artist, at most */
#define QS_SPENT    4                   /* the pass's budget is */
/* what the database was asked of a row, in its sort field */
enum { QD_NONE,     /* nothing yet */
       QD_MISS,     /* its path, which the copy does not hold as written */
       QD_DONE };   /* found, or looked for in every way */

/* the d-th row out from row at: at, at + 1, at - 1, at + 2... */
static int q_near(int at, int d)
{
    return d & 1 ? at + (d + 1) / 2 : at - d / 2;
}

/* row k's file, and the name it shows until the database names it. False
   when that takes the drive and the drive is down: nothing is read. */
static bool queue_file(struct column *c, int k)
{
    struct item *it = &c->items[k];
    int idx = (q_first + k) % q_amount;
    bool cached = playlist_track_cached(NULL, idx);
    if (!cached && !disk_up())
        return false;
    unsigned long t0 = NOW_US();
    struct playlist_track_info info;
    it->name = "?";
    it->sort = QD_DONE;
    if (playlist_get_track_info(NULL, idx, &info) >= 0
        && (it->file = arena_str(c->ar, info.filename)))
    {
        it->name = pl_pretty(c->ar, it->file);
        it->key = is_episode(it->file) ? 0 : dir_key(it->file);    /* a show's: from the database */
        it->sort = QD_NONE;
    }
    queue_stat.rows++;
    if (!cached)
    {
        queue_stat.from_file++;
        queue_stat.read_us = MAX(queue_stat.read_us, NOW_US() - t0);
    }
    return true;
}

/* row k's title, artist and cover, by its path in the database's copy */
static void queue_title(struct column *c, int k)
{
    struct item *it = &c->items[k];
    struct tagcache_search tcs;
    it->sort = QD_MISS;
    if (!tagcache_find_index(&tcs, it->file))
        return;
    db_col = c;
    pltrack_hit(&tcs, k);
    tagcache_search_finish(&tcs);
    it->sort = QD_DONE;
}

/* how the database can be asked now */
enum { DB_NOT,      /* a commit holds it, or its copy is on its way */
       DB_PATH,     /* by path, at once: its copy is in RAM */
       DB_PASS };   /* by a pass off the drive: there is no copy to wait for */
static int db_how(void)
{
    const struct tagcache_stat *st = tagcache_get_stat();
    if (!st || !st->ready || st->commit_step)
        return DB_NOT;
    if (st->ramcache)
        return DB_PATH;
    return ram_coming() ? DB_NOT : DB_PASS;
}

int queue_step(unsigned long budget_us)
{
    struct column *c = &qcol;
    if (!ui.q_open || q_book || !c->count)
        return 0;
    unsigned long t0 = NOW_US();
    struct arena *a = c->ar;
    if (a->str_used && a->size - a->items_used - a->str_used < 2 * Q_REACH * Q_ROW_STR
        && lift.c != c)
    {
        for (int i = 0; i < c->count; i++)
        {
            struct item *it = &c->items[i];
            it->name = it->sub = it->file = NULL;
            it->fit_w = it->sfit_w = 0;
            it->sort = QD_NONE;
        }
        a->str_used = 0;
    }
    int db = db_how();
    /* what shows, then where the wheel is heading */
    int at[2] = { clampi((c->pos + 128) >> 8, 0, c->count - 1), c->sel };
    int res = 0, owed = 0;
    for (int j = 0; j < 2 && !(res & QS_SPENT); j++)
        for (int d = 0; d < Q_REACH; d++)
        {
            int k = q_near(at[j], d);
            if (k < 0 || k >= c->count)
                continue;
            struct item *it = &c->items[k];
            bool work = !it->name;
            if (work && !queue_file(c, k))
            {
                res |= QS_MORE;     /* the drive is waking */
                continue;
            }
            if (db == DB_PATH && it->file && it->sort == QD_NONE)
            {
                queue_title(c, k);
                work = true;
            }
            owed += it->sort == QD_MISS || (db == DB_PASS && it->sort == QD_NONE);
            if (!work)
                continue;
            res |= QS_NAMED;
            if (NOW_US() - t0 >= budget_us)
            {
                res |= QS_MORE | QS_SPENT;
                break;
            }
        }
    /* at rest and all read: the pass, for those the database owes a
       look in every case, or any look at all */
    if (owed && db && !(res & QS_MORE) && !col_moving(c))
    {
        if (db == DB_PASS && !disk_up())
            return res | QS_MORE;
        int n = 0;
        for (int j = 0; j < 2; j++)
            for (int d = 0; d < Q_REACH; d++)
            {
                int k = q_near(at[j], d);
                if (k < 0 || k >= c->count)
                    continue;
                struct item *it = &c->items[k];
                if (!it->file || it->sort == QD_DONE)
                    continue;
                it->sort = QD_DONE;
                it->fit_w = it->sfit_w = 0;
                /* the playlist's paths may name their volume, the database's not */
                pl_hs[n++] = (struct plhash){ path_hash(db_rel(it->file)), k };
            }
        db_col = c;
        db_pass(n, pltrack_path, pltrack_hit);
        queue_stat.passes++;
        res |= QS_NAMED;
    }
    queue_stat.step_us = MAX(queue_stat.step_us, NOW_US() - t0);
    return res & (QS_NAMED | QS_MORE);
}

/* a book's chapters stand in for the queue while one plays: the rows are
   bcol's own */
bool q_book;

/* PREV or NEXT was pressed over Up next: queue_follow() */
static bool q_follow;

/* the queue's column read again, its selection on row sel (-1: the
   track playing). False when there is nothing to list. */
bool queue_load(int sel)
{
    struct column *c = &qcol;
    int ch = book_live_at(&bcol, playing_id3());
    q_book = ch >= 0 && bcol.count > 1;
    q_amount = playlist_amount();
    if (q_amount <= 0 && !q_book)
        return false;
    memset(c, 0, sizeof(*c));
    c->two = true;
    q_follow = false;
    if (q_book)
    {
        c->kind = K_CHAPTERS;
        c->ar = &barena;
        c->items = bcol.items;
        c->count = bcol.count;
        c->sel = ch;
    }
    else
    {
        c->kind = K_QUEUE;
        c->ar = &qarena;
        qarena.items_used = qarena.str_used = 0;
        int n = MIN(q_amount, (int)(qarena.size / (sizeof(struct item) + 48)));
        c->items = arena_items(&qarena, n);
        memset(c->items, 0, n * sizeof(struct item));
        c->count = n;
        int now = playlist_get_display_index() - 1;
        q_base = clampi(sel >= 0 ? q_base : now - n / 2, 0, q_amount - n);
        q_first = (playlist_get_first_index(NULL) + q_base) % q_amount;
        c->sel = clampi(sel >= 0 ? sel : now - q_base, 0, n - 1);
    }
    c->pos = c->sel * 256;
    c->open_row = c->sel;
    tw_set(&c->open_tw, 256);
    c->close_row = -1;
    return true;
}

int queue_row_now(void)
{
    int k = playlist_get_display_index() - 1 - q_base;
    return !q_book && k >= 0 && k < qcol.count ? k : -1;
}

/* PREV or NEXT pressed with Up next open: its selection goes to the
   track or chapter that comes of it, once playback has it (the skip is
   a message to the audio thread). Under its menu, a lifted row or its
   Track Info, which are about a row, once they are gone; a row dropped
   keeps the selection, the list being read again. Nothing is asked
   twice: what plays when the wait runs out stays where it is. */
#define Q_FOLLOW_TICKS  (3 * HZ)
static int q_follow_from;       /* the row playing as the key was pressed */
static long q_follow_until;

static int q_row_playing(void)
{
    return q_book ? book_live_at(&bcol, playing_id3()) : queue_row_now();
}

void queue_follow(void)
{
    if (!ui.q_open)
        return;
    if (!q_follow)
        q_follow_from = q_row_playing();
    q_follow = true;
    q_follow_until = current_tick + Q_FOLLOW_TICKS;
}

bool queue_follow_step(void)
{
    if (!q_follow || !ui.q_open)
        return q_follow = false;
    if (ui.qm_open || lift.c == &qcol || ui.view)
        return false;
    int k = q_row_playing();
    if (k == q_follow_from)
    {
        q_follow = TIME_BEFORE(current_tick, q_follow_until);
        return false;
    }
    q_follow_from = k;      /* a second press may be on its way */
    if (k < 0)
        return queue_load(-1);  /* past the window: around the track */
    if (k == qcol.sel)
        return false;
    select_row(&qcol, k);
    return true;
}

void queue_show(bool open)
{
    if (open && !queue_load(-1))
        return;
    qm_reset();
    scene_capture();
    ui.q_open = open;
    if (open)
        seek_cancel();      /* the wheel is the rows' now */
    go(open ? TK_QUEUE_OPEN : TK_QUEUE_CLOSE, open ? "queue open" : "queue close");
}

void queue_back(void)
{
    if (!queue_load(qcol.sel))
        return;
    scene_capture();
    ui.q_open = true;
    go(TK_QUEUE_OPEN, "queue back");
}

void queue_play(void)
{
    if (q_book)
        book_start(qcol.sel, false);
    else
        playlist_start((q_first + qcol.sel) % q_amount, 0, 0);
    queue_show(false);
}

/* ---------- its menu ---------- */
/* a long SELECT on one of its rows opens a menu beside it, as the
   browser's does one level deeper; input.c fills and reads it, the loop
   opens it over time (qm_p) */
struct item qm_items[MENU_MAX];
struct column qmcol;
int qm_p;            /* 0..256, how far it is open, linear */
int qm_from;
unsigned long qm_t0;
int qm_k;            /* the Up next row it is for */
int qm_ep = -1;      /* its episode's database entry, -1 none */
bool qm_ep_done;     /* that episode counts as played */

/* Up next's menu, a row lifted, a rating being set: all let go */
void qm_reset(void)
{
    ui.qm_open = ui.rate_edit = false;
    if (lift.c == &qcol)
        lift.c = NULL;
    qm_p = 0;
}
