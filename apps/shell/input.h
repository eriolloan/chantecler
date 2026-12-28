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

#ifndef SHELL_INPUT_H
#define SHELL_INPUT_H

/* What a button does. Shared between the shell's files; not part of
   the core contract (that is shell.h). */

#include "shell/shell_internal.h"

/* The queue a new one replaces is kept, when it played music: the core
   renames its control file to .old as it makes the new one; the shell
   takes that file, with where the queue stood. Taking it back swaps the
   two, so neither is lost. */
#define PQ_FILE     ROCKBOX_DIR "/prev_queue"
#define PQ_INFO     ROCKBOX_DIR "/prev_queue.dat"
#define PQ_TMP      ROCKBOX_DIR "/prev_queue.tmp"
struct pqinfo {
    int32_t index, elapsed, offset, amount;
    uint32_t crc, key;          /* its track's name, as the core checks it;
                                   its cover */
    char path[MAX_PATH], title[64];
    char path2[MAX_PATH];       /* a track further on, its cover under the
                                   first as a playlist's; empty for none */
};

/* the press, offered down the precedence; false: nothing took it */
void handle(long btn);

/* what a press ends up doing, called from the loop and from each other */
void enter(void);                   /* the selected row: open, or play */
void move_sel(struct column *c, int dir);
void section_list(struct column *c, int e);     /* a home entry's level 0 */
void home_refresh(void);            /* home's rows, counts and panels again */
void resume_find(void);             /* the resume track, read from the disk */
void recent_sync(void);             /* Music > Recent, from the playing track */
void np_toggle(bool open);          /* Now Playing in or out */
void np_resume_open(void);          /* open it on the resume track */
/* a settings panel over this one: its rows and the state they use */
void panel_open(struct column *n, const struct prow *src, int nsrc,
                struct pstate *ps);
bool effects_shown(void);           /* Audio Effects has the screen */
void seek_apply(void);              /* the lookup the wheel set */
void seek_wind(void);               /* PREV/NEXT held: wind on */
#ifdef HAVE_WHEEL_POSITION
void seek_wheel(void);              /* the wheel's absolute position */
#endif
void pq_play(void);                 /* the previous queue takes over */
void pq_select(void);
void menu_reset(struct column *m, struct item *buf);
void menu_add(struct column *m, int act, const char *name);

/* Add Tracks' store: paths kept in the order checked, found by hash */
bool at_add(const char *file);
void at_drop(int i);
void at_pack(void);
void at_index(void);
const char *at_file(int i);
bool at_check(const struct column *c, int k, int d, bool on);
int at_last(int d);
void addt_open(void);
bool load_review(struct column *c);

/* the previous queue, kept in a file so Up next can put it back */
bool pq_read(struct pqinfo *q);
bool pq_write(const struct pqinfo *q);
bool pq_capture(struct pqinfo *q);

#endif /* SHELL_INPUT_H */
