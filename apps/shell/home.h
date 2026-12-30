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

#ifndef SHELL_HOME_H
#define SHELL_HOME_H

/* The home screen: its menu and the panel beside it. That panel tells
   the podcast and the book heard last, walked out of the database a
   slice a pass. This file owns that state and draws it; what a press
   on home does is input.c's. */

#include "shell/shell_internal.h"

/* its menu, a column of its own, and its rows */
extern const char *const home_names[];  /* the entries, by section (H_*) */
extern struct column hcol;
extern struct item home_items[];
extern int home_ent[];                  /* row -> entry */

/* the podcast heard last, or the newest, for its panel */
struct podpanel {
    bool any, in_prog;
    char show[52], ep[64], path[MAX_PATH];
    uint32_t key;
    int left_min, unread;
};
extern struct podpanel pod;

/* the book heard last, for its panel; left_other: what is left of its
   files but the one playing, which counts down live */
struct bookpanel {
    bool heard;
    int count;
    char title[52], path[MAX_PATH];
    uint32_t key;
    long left_other, left_file;
};
extern struct bookpanel bk;
extern bool pod_known, bk_known;    /* a panel is restored or walked */

/* the panels walk every filename in the database: owed walks go a slice
   per pass of the loop (sw_step), never in a press */
#define OWE_POD  1u
#define OWE_BOOK 2u
extern unsigned scans_owed;
bool sw_step(void);     /* a slice of what is owed; true: a panel changed */
bool sw_busy(void);     /* a walk is owed or under way */
void sw_stop(void);     /* the walk under way given up, owed again */

/* what home reads when it opens: the walks owed, the playlists counted */
void home_scan(void);
/* home opened before the database was up: true once it caught up */
bool home_watch(void);

extern bool title_morph;    /* this frame the selected label is the title's */

/* a count and its noun, "No albums", "1 album", "12 albums" */
void fmt_count(char *buf, size_t n, int v, const char *noun);

void draw_home(int dx, int alpha, int st_ms, int st_step);  /* its menu */
void draw_hpanel(int dx, int alpha);                        /* the panel beside it */

#endif /* SHELL_HOME_H */
