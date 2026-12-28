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

/* Add Tracks: the tracks checked for a playlist while the library is
   browsed for them, and their list under review. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/loaders.h"
#include "shell/playlists.h"
#include "shell/addtracks.h"

/* the picker and what it has checked; its paths live in level 1's more
   (PLTRACKS_MEM), which input.c lends it while it is open */
struct addtrk addt;

bool addt_on(void) { return addt.on; }

int at_find(const char *file)
{
    uint32_t h = path_hash(db_rel(file));
    for (unsigned s = h & (AT_SLOTS - 1); addt.slot[s] >= 0; s = (s + 1) & (AT_SLOTS - 1))
    {
        const struct asel *e = &addt.e[addt.slot[s]];
        if (e->h == h && e->file && !strcasecmp(db_rel(e->file), db_rel(file)))
            return addt.slot[s];
    }
    return -1;
}

static void at_slot(int i)
{
    unsigned s = addt.e[i].h & (AT_SLOTS - 1);
    while (addt.slot[s] >= 0)
        s = (s + 1) & (AT_SLOTS - 1);
    addt.slot[s] = i;
}

void at_index(void)
{
    memset(addt.slot, 0xff, sizeof(addt.slot));
    for (int i = 0; i < addt.n; i++)
        at_slot(i);
}

/* the count kept for a row, made when it has none; full, they all go */
struct acnt *at_cnt(uint32_t id)
{
    for (int pass = 0; pass < 2; pass++)
    {
        unsigned s = id % AT_CNTS;
        for (int i = 0; i < AT_CNTS; i++, s = (s + 1) % AT_CNTS)
        {
            if (!addt.cnt[s].id)
                addt.cnt[s].id = id;
            if (addt.cnt[s].id == id)
                return &addt.cnt[s];
        }
        memset(addt.cnt, 0, sizeof(addt.cnt));
    }
    return NULL;
}

/* what names row k among the rows that hold tracks; 0, it holds none */
uint32_t at_cid(const struct column *c, int k)
{
    int t = c->kind == K_ARTISTS ? 1 : c->kind == K_ALBUMS ? 2 : c->kind == K_GENRES ? 3 : 0;
    if (!t)
        return 0;
    return (path_hash(c->items[k].name) ^ (uint32_t)c->items[k].seek * 2654435761u) * 4 + t;
}

/* false: no room for one more */
bool at_add(const char *file)
{
    if (at_find(file) >= 0)
        return true;
    size_t len = strlen(file) + 1;
    if (addt.n >= PL_TRACKS
        || (addt.n + 1) * sizeof(struct asel) + addt.str_used + len > PLTRACKS_MEM)
        return false;
    addt.str_used += len;
    char *s = (char *)addt.e + PLTRACKS_MEM - addt.str_used;
    memcpy(s, file, len);
    addt.e[addt.n] = (struct asel){ path_hash(db_rel(file)), s };
    at_slot(addt.n++);
    addt.gen++;
    return true;
}

/* one out: its place stays, empty, until at_pack() closes them all up */
void at_drop(int i)
{
    addt.e[i].file = NULL;
    addt.gen++;
}

void at_pack(void)
{
    int n = 0;
    for (int i = 0; i < addt.n; i++)
        if (addt.e[i].file)
            addt.e[n++] = addt.e[i];
    addt.n = n;
    at_index();
}

const char *at_file(int i) { return addt.e[i].file; }


/* ---------- Add Tracks: the selection listed ---------- */
/* Review Selection lists the tracks checked, in the order they were. The
   rows point at the picker's own paths, which stand while it is open, and
   are named a block at a time as they show, as the queue's rows are: one
   database pass a block, and the names made so far go when the memory
   runs short. */
#define RV_BLOCK    32
#define RV_ROW_STR  512     /* a row's name, title and artist, at most */
void review_fill(struct column *c, int k)
{
    struct arena *a = c->ar;
    if (a->size - a->items_used - a->str_used < RV_BLOCK * RV_ROW_STR)
    {
        for (int i = 0; i < c->count; i++)
        {
            struct item *it = &c->items[i];
            it->name = it->sub = NULL;
            it->fit_w = it->sfit_w = 0;
        }
        a->str_used = 0;
    }
    int b0 = MAX(k - RV_BLOCK / 2, 0), b1 = MIN(b0 + RV_BLOCK, c->count), n = 0;
    for (int i = b0; i < b1; i++)
    {
        struct item *it = &c->items[i];
        if (it->name)
            continue;
        it->name = pl_pretty(a, it->file);
        pl_hs[n++] = (struct plhash){ path_hash(db_rel(it->file)), i };
    }
    db_col = c;
    db_pass(n, pltrack_path, pltrack_hit);
}

/* the rows for what is checked; false when nothing is */
bool load_review(struct column *c)
{
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    for (int i = 0; i < addt.n; i++)
    {
        const char *file = at_file(i);
        struct item *it = file ? arena_items(a, 1) : NULL;
        if (!file)
            continue;
        if (!it)
            break;
        memset(it, 0, sizeof(*it));
        it->file = file;
        c->count++;
    }
    return c->count > 0;
}
