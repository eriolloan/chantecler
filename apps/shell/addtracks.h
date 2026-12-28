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

#ifndef _SHELL_ADDTRACKS_H_
#define _SHELL_ADDTRACKS_H_

/* Add Tracks' store: the tracks checked for a playlist. They are kept
   by path in the order checked and found by hash, with the counts
   their rows show and the list of them under review. What a press does
   with them is input.c's; how a row shows them, rows.c's. */

#include "shell/shell_internal.h"

/* Add Tracks: the library browsed for a playlist. Tracks are checked
   there, one by one or by the album, the artist, the genre, and go to the
   playlist together. Kept by path in the order checked, in the memory
   level 1 has for a playlist's tracks, and found by hash. A row that
   holds tracks is whole or in part by what the database says its tracks
   are, whichever way they were checked: read when the row shows, and
   again once the checked tracks changed (gen). */
struct asel { uint32_t h; const char *file; };
struct acnt { uint32_t id, gen; uint16_t n, tot; };     /* checked, of all its tracks */
#define AT_SLOTS    16384       /* twice the most kept, PL_TRACKS */
#define AT_CNTS     2048
/* Add Tracks: the picker over a playlist, and what it has checked */
struct addtrk {
    bool on;
    char pl[MAX_PATH];      /* the playlist they are for */
    char name[64];
    int n;
    uint32_t gen;           /* one more each time the tracks checked change */
    bool stale;             /* a row shows a count not read yet: draw again */
    unsigned long scan_us;  /* when the last count was read: one a frame */
    int last, last_d, last_up;  /* the track checked last, and its list */
    struct asel *e;
    size_t str_used;        /* the paths, from the top down */
    int16_t slot[AT_SLOTS];
    struct acnt cnt[AT_CNTS];
};
extern struct addtrk addt;
bool addt_on(void);             /* the picker is up */

/* paths kept in the order checked, found by hash */
int at_find(const char *file);  /* the place a checked path has, -1 none */
bool at_add(const char *file);  /* false: no room for one more */
void at_drop(int i);            /* one out: its place stays until at_pack() */
void at_pack(void);
void at_index(void);            /* the hash made again, from the paths */
const char *at_file(int i);

/* what a row's tracks have checked, counted and kept */
struct acnt *at_cnt(uint32_t id);
uint32_t at_cid(const struct column *c, int k);

/* the selection under review: its rows, named a block at a time */
bool load_review(struct column *c);
void review_fill(struct column *c, int k);

#endif /* _SHELL_ADDTRACKS_H_ */
