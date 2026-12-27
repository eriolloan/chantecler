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

#ifndef SHELL_NPDRAW_H
#define SHELL_NPDRAW_H

/* Now Playing, Up next over it, and the quick screen. Shared between
   the shell's files; not part of the core contract (that is shell.h). */

#include "shell/shell_internal.h"

/* a reproducible button: its caption, the value it shows (text, or a
   gauge when val is NULL), what the wheel does, what the click does.
   arg picks the setting for the shared handlers. A surface places its
   buttons on a grid, in reading order; PREV/NEXT walk them, round the
   end; the wheel and the click always go to the one in focus. The
   quick screens and Now Playing's bottom row are made of these. */
struct qs_btn {
    const char *cap;
    const char *(*val)(int arg, char *buf, size_t n);
    int (*gauge)(int arg);          /* 0-256 */
    void (*step)(int arg, int d);   /* the wheel, d = signed notches */
    void (*act)(int arg);           /* the click */
    signed char arg;
    unsigned char chev;             /* leads to another screen */
};


/* a volume as the overlay words it, 0..100 */
int vol_pct(int v);

/* the backlight, eased to the level a setting or the quick screen asks */
bool light_easing(void);        /* still moving */
bool light_step(unsigned long t);   /* one step; true if it changed */
int light_pct(void);            /* where it stands, 0..100 */
void light_by(int dir);         /* a notch up or down */

/* the playing entry's address and the chips' settings, taken once at
   setup while audio is idle */
void np_setup(void);
const struct qs_btn *np_chip_at(int i);
int np_nchips(void);            /* how many show: the speed chip comes and goes */

/* the sheet, drawn from its top edge y at opacity a */
void draw_np_meta(int x0, int y, int a);
void draw_np_prog(int x0, int y, int a);
void draw_np_chips(int x0, int y, int a);
void draw_queue(int x0, int py);    /* Up next and its menu, over the sheet */

/* the chapter el ms into a file the database knows as one, NULL for none */
const struct item *file_chapter(const struct mp3entry *id3, long el);

/* the quick screen, its band from y down */
int qs_cells(void);
const struct qs_btn *qs_btn_at(int i);
void draw_qs(int y, int a);

#endif /* SHELL_NPDRAW_H */
