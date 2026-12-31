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

#ifndef _SHELL_LAUNCH_H_
#define _SHELL_LAUNCH_H_

/* A press that plays. Now Playing opens at once on the track pressed;
   its queue is made and started under that opening, by the covers'
   thread when it can (launch_job), by the loop otherwise. Until the
   core plays that track, its tags are the launch's own (pend_*). Also
   the track a resume would start, read from the disk away from the
   press. The loop owns a launch; the covers' thread only runs it. */

#include "shell/shell_internal.h"

enum { LA_NONE, LA_LIST, LA_PLFILE, LA_BOOK };   /* what a launch plays */
/* Now Playing opens on it, the queue of kind made under its opening:
   c's tracks (its first alone when one), or the playlist file listed;
   track idx started at el ms, byte off */
void launch_ask(int kind, const struct column *c, bool one,
                const struct item *it, int idx, long el, long off);
void launch_cancel(void);

/* the loop's side */
bool launch_waiting(void);  /* asked and not run yet */
void launch_settle(void);   /* wait it out: a list or the queue is read next */
void launch_run(void);      /* run it now, ahead of a button; a failure told */
bool launch_fail(void);     /* its queue could not be made: Now Playing closes */
bool launch_ran(void);
bool launch_asked(void);    /* handed to the loop, not to the covers' thread */
bool launch_noticed(void);  /* the covers' thread ran it: true once, draw */
/* the covers' thread's side: make the queue, start it; true when it did */
bool launch_job(void);

/* a sound start begins: timed (stats.h), the covers' decodes held */
void snd_start(char how);

/* the launch's track, shown until the core plays it */
extern bool pend_on;
extern struct mp3entry pend_id3;
extern uint32_t pend_key, pend_show;    /* its cover's keys */
bool pend_watch(void);      /* the core has it now: true once */
/* the track Now Playing shows: the launch's, else the one playing */
struct mp3entry *shown_id3(void);

/* a book: chapter k of the live one, or on with the selected one */
void book_start(int k, bool anim);
void book_resume(void);

/* the track a resume would start */
extern bool resume_ok;              /* it was read */
extern bool resume_pending;         /* a press asked for the resume */
extern bool resume_scan;            /* Now Playing opened empty: read it */
extern char resume_path[MAX_PATH];
extern struct mp3entry resume_id3;  /* its tags, valid with resume_ok */
extern uint32_t resume_key, resume_show;
void resume_find(void);             /* read from the disk, once per track */
bool resume_any(void);              /* read already, or saved to be read */

#endif /* _SHELL_LAUNCH_H_ */
