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

/* The interface's measurement. What every frame, every loop pass and
   every launch cost, kept in RAM and written to .rockbox/frames.txt on
   USB (write_log), with one keyed line for tools/ipod6g/verdict.sh.

   This file owns the sessions, the late frames and the freezes; it
   never reads nor writes the interface's state (shell_internal.h).
   The counters that belong to one piece of logic stay with that logic
   and are declared here for the log to read. All of it runs on the
   main loop's thread. */

#ifndef _SHELL_STATS_H_
#define _SHELL_STATS_H_

#include "plugin.h"

/* ---------- a pass, cut up ---------- */
/* where the time went between two frames: the previous frame's draw and
   lcd_update, after it (a playback start, the yield to the other
   threads), then outside our code, input, per-frame update, get_time */
struct seg { unsigned long draw, lcd, after, outside, input, update, clock; };
/* the loop fills it as the pass goes; the last frame's draw and
   lcd_update are seg_prev's, known only once the frame is over */
extern struct seg seg_prev, seg_cur;

/* ---------- sessions: the frames of one animation ---------- */
/* a session begins with what the user asked for, named here */
void session_mark(const char *what);
extern const char *pending_what;    /* that name, "idle" between sessions */
bool session_on(void);              /* a session is under way */
void session_frame(unsigned long start_us, unsigned long draw_us);
void session_end(void);

/* ---------- the loop's longest passes ---------- */
#define WD_US   100000ul    /* a pass longer than this is logged */
void wd_pass_begin(void);   /* the pass starts: its watchers and the drive */
void wd_watch(const char *name, unsigned long *t0);     /* a step of it */
void wd_note(unsigned long work_us, unsigned long handle_us,
             long btn, int view, bool np, bool tk);

#ifdef HAVE_THREAD_CPU_TIME
void cpu_frame_start(void);         /* the frame begins: the gap is over */
void lcd_cpu_begin(void);
void lcd_cpu_end(unsigned long us);
void lcd_cpu_roll(void);            /* this frame's lcd_update becomes the last's */
#endif

/* the log, written when the host takes the disk */
void write_log(void);

/* ---------- counters this file only reads ---------- */
/* the covers, drawn and decoded: shell.c's loader and drawing own them */
extern bool art_decoding, dec_prev;
extern unsigned long us_art, art_prev;
/* the slowest scene node of the frame being drawn */
extern unsigned long node_worst_us;
extern int node_worst_kind;
const char *kind_name(int k);       /* its kind's name, shell.c's scene */
/* the drive woken by the loop or for the user, since boot */
#define DW_LOOP 1
#define DW_USER 2
extern int disk_wakes[2];
/* the panels' walks, their slowest */
extern unsigned long sw_entry_max, sw_done_max, sw_begin_max, sw_skip_max;
/* the press to the first sample, and the queue made under the opening,
   each kept apart for the two kinds of start */
#define SND_SILENCE 0       /* nothing was playing */
#define SND_OVER    1       /* a track was, and its buffer is dropped */
extern int snd_n;
extern unsigned long snd_max_ms[2], launch_max_ms[2];
/* the covers' waits, and the column loads the database made wait */
extern unsigned long aw_max[2];
extern int aw_late, db_defers;
/* the covers, the grid, the database and the list loads, all at once */
void art_log(int fd);

/* ---------- counters this file keeps for the screens ---------- */
/* what home reads at start: library counts, podcasts, the resume track */
extern unsigned long home_us[3];
extern unsigned long resume_us[2];  /* resume_find worst: playlist, tags */
/* Up next's rows: those read, those read from the playlist's file and
   the slowest such read; the passes over the database; the slowest
   queue_step */
struct queue_stat {
    int rows, from_file, passes;
    unsigned long read_us, step_us;
};
extern struct queue_stat queue_stat;
/* walks for the episodes or the books: over every file, over those found */
extern unsigned fw_full, fw_cached;

#endif /* _SHELL_STATS_H_ */
