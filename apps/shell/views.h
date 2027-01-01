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

#ifndef _SHELL_VIEWS_H_
#define _SHELL_VIEWS_H_

/* The table of the views, the screens that take the browser's place.
   Each view (ui.view, V_*) is one struct view its file exports, and the
   table is the only place that names them all. input.c feeds the one
   up its buttons, scene.c draws it, the main loop asks whether it moves
   and gives each its pass. A new view is its V_*, its file and its line
   in views.c; what opens it calls its own entry. */

#include <stdbool.h>

/* what a view keeps the buttons over: under the rest, it gets none */
#define VO_NP       1   /* Now Playing, when it was opened over it */
#define VO_QS       2   /* the quick screen */

/* what a view's pass tells the main loop */
#define VS_DIRTY    1   /* its picture changed: a frame is owed */
#define VS_ANIM     2   /* and the frame after it differs, whatever moving says */
#define VS_BUSY     4   /* work is under way: the next pass does not wait */
#define VS_CLOSE    8   /* the thumb is followed: it waits a tick at most */

struct view {
    /* a button while it is up; false lets it fall through */
    bool (*handle)(long b);
    /* dx: its own slide, alpha: 0..256 */
    void (*draw)(int dx, int alpha);
    /* up, its picture still changes at now; NULL: never by itself */
    bool (*moving)(unsigned long now);
    /* a pass of the main loop, up or not (VS_*); NULL: nothing to do */
    unsigned (*step)(void);
    /* the screen is given up (passes_stop): what the view holds open
       between two passes, closed; NULL: nothing held */
    void (*stop)(void);
    unsigned char over;     /* VO_* */
};

/* the view up is a screen over Now Playing, not a view under its sheet:
   the keyboard, and Track Info when Up next opened it */
bool view_over_np(void);
/* a button to the view up, if it has the buttons there; false: none
   took it */
bool view_handle(long b);
/* the view V_* drawn: the one leaving is drawn after ui.view let go */
void view_draw(int view, int dx, int alpha);
/* the view up still changes at now */
bool view_moving(unsigned long now);
/* what a view computes once, at boot (setup) */
void views_init(void);
/* every view's stop, for passes_stop */
void views_stop(void);
/* every view's pass, VS_* of them all */
unsigned views_step(void);

#endif /* _SHELL_VIEWS_H_ */
