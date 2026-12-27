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

/* The playlists: the core's catalog of .m3u files, their rows (the
   first two tracks' covers, in the order the file lists them), the
   tracks of one, and making them -- new, renamed, appended to,
   reordered, deleted.

   A playlist is a file of paths, which the database may or may not
   know: a row's cover comes from a pass over the database matching
   those paths, hashed, never a lookup per line. */

/* Up next: the queue as rows -- the playlist the core is playing, named
   a block at a time, or a book's chapters standing in for it while one
   plays. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/loaders.h"
#include "shell/playlists.h"
#include "shell/widgets.h"
#include "shell/queue.h"

/* ---------- the queue ---------- */
/* the queue, over Now Playing */
struct column qcol;
struct arena qarena;
int q_first, q_amount;
/* queue rows are named a block around the first that shows at a time: their
   files from the playlist, then one pass over the database for title,
   artist and cover, as a playlist's tracks are. A full arena lets the names
   made so far go; they are made again as they show, unless a row is lifted
   and the rows are not in the playlist's order. */
#define Q_BLOCK     32
#define Q_ROW_STR   (MAX_PATH + 256)    /* a row's file, title and artist, at most */
void queue_fill(struct column *c, int k)
{
    struct arena *a = c->ar;
    if (a->size - a->items_used - a->str_used < Q_BLOCK * Q_ROW_STR && lift.c != c)
    {
        for (int i = 0; i < c->count; i++)
        {
            struct item *it = &c->items[i];
            it->name = it->sub = it->file = NULL;
            it->fit_w = it->sfit_w = 0;
        }
        a->str_used = 0;
    }
    int b0 = MAX(k - Q_BLOCK / 2, 0), b1 = MIN(b0 + Q_BLOCK, c->count), n = 0;
    for (int i = b0; i < b1; i++)
    {
        struct item *it = &c->items[i];
        struct playlist_track_info info;
        if (it->name)
            continue;
        it->name = "?";
        if (rb->playlist_get_track_info(NULL, (q_first + i) % q_amount, &info) < 0
            || !(it->file = arena_str(a, info.filename)))
            continue;
        it->name = pl_pretty(a, it->file);
        it->key = is_episode(it->file) ? 0 : dir_key(it->file);    /* a show's: from the database */
        /* the playlist's paths may name their volume, the database's not */
        pl_hs[n++] = (struct plhash){ path_hash(db_rel(it->file)), i };
    }
    db_col = c;
    db_pass(n, pltrack_path, pltrack_hit);
}

/* a book's chapters stand in for the queue while one plays: the rows are
   bcol's own */
bool q_book;

/* the queue's column read again, its selection on row sel (-1: the
   track playing). False when there is nothing to list. */
bool queue_load(int sel)
{
    struct column *c = &qcol;
    int ch = book_live_at(&bcol, playing_id3());
    q_book = ch >= 0 && bcol.count > 1;
    q_amount = rb->playlist_amount();
    if (q_amount <= 0 && !q_book)
        return false;
    rb->memset(c, 0, sizeof(*c));
    c->two = true;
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
        rb->memset(c->items, 0, n * sizeof(struct item));
        c->count = n;
        q_first = rb->playlist_get_first_index(NULL);
        c->sel = clampi(sel >= 0 ? sel : rb->playlist_get_display_index() - 1, 0, n - 1);
    }
    c->pos = c->sel * 256;
    c->open_row = c->sel;
    tw_set(&c->open_tw, 256);
    c->close_row = -1;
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

void queue_play(void)
{
    if (q_book)
        book_start(qcol.sel, false);
    else
        rb->playlist_start((q_first + qcol.sel) % q_amount, 0, 0);
    queue_show(false);
}
