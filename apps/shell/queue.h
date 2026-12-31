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

#ifndef SHELL_QUEUE_H
#define SHELL_QUEUE_H

/* Up next, over Now Playing. Shared with the shell's input and drawing;
   not part of the core contract (that is shell.h). */

#include "shell/shell_internal.h"

extern struct column qcol;      /* the queue's rows */
extern struct arena qarena;
extern int q_first;             /* the playlist index row 0 names */
extern int q_amount;            /* how many tracks the playlist holds */
extern bool q_book;             /* the rows are a book's chapters, bcol's own */

/* name rows, what shows first, for budget_us at most and one row at
   least: once a pass of the main loop, never from a frame. QS_NAMED: a
   row changed, draw; QS_MORE: rows are still to read, come back soon. */
#define QS_NAMED    1
#define QS_MORE     2
int queue_step(unsigned long budget_us);

/* read the column again, its selection on row sel (-1: the track
   playing). False when there is nothing to list. */
bool queue_load(int sel);
/* the row of the track playing; -1 when it is none of them */
int queue_row_now(void);
/* PREV or NEXT pressed: the selection is to go to what plays next */
void queue_follow(void);
/* once a pass of the main loop: true when the selection moved */
bool queue_follow_step(void);

void queue_show(bool open);     /* open or close it, with its transition */
void queue_back(void);          /* open it again on the row it was closed on */
void queue_play(void);          /* play the selected row, and close */

/* ---------- the previous queue, and Music › Recent ---------- */
/* the queue replaced last, kept in a file so Up next can put it back */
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
enum { RC_TRACK, RC_PREV };     /* Recent's rows: a track, the queue */
bool pq_read(struct pqinfo *q);
bool pq_write(const struct pqinfo *q);
/* the previous queue takes the place of the one in place, which becomes
   the previous one when it played music; false when nothing swapped or
   the core would not resume */
bool pq_swap(void);
/* a new queue, as playlist_create makes it; the one it replaces kept
   when it played music */
int queue_new(const char *dir, const char *file);
/* Music › Recent's list, the kept queue its first row */
bool load_recent(struct column *c);
/* a queue replaced or taken back: Recent's lists read again, each on the
   row it was on */
void recent_sync(void);
/* the loop's pass over a replacement made off its thread: the lists
   read again once no launch holds them */
bool recent_settle(void);

/* its menu, a column beside the row it is for */
extern struct item qm_items[];
extern struct column qmcol;
extern int qm_p;        /* 0..256, how far it is open, linear */
extern int qm_from;     /* where that opening started from */
extern unsigned long qm_t0;
extern int qm_k;        /* the Up next row it is for */
extern int qm_ep;       /* its episode's database entry, -1 none */
extern bool qm_ep_done; /* that episode counts as played */
void qm_reset(void);    /* the menu closed, a lifted row and a rating let go */

#endif /* SHELL_QUEUE_H */
