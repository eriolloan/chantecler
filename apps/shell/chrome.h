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

#ifndef SHELL_CHROME_H
#define SHELL_CHROME_H

/* The status bar, the title and header, the database's bar in it, and
   the toasts. Shared between the shell's files; not part of the core
   contract (that is shell.h). */

#include "shell/shell_internal.h"

/* a note glyph, centred in the box, at an opacity */
void draw_note(int x, int y, int w, int h, unsigned col, int a);

/* the title and the header of level d */
void draw_title(int x, int d, int alpha);
void draw_count(int d, int x, int y, int alpha);
void draw_header(int d, int x, int y, int alpha);
const char *sub_pre(void);              /* a subtitle's muted prefix */
void sub_label_at(int *x, int *y);      /* where the title grows from */

/* the database at work: its line and bar in level d's header */
void hdr_db(int d);
int db_wait(void);          /* -1 idle, else 0..256 or BAR_UNKNOWN */
bool db_pending(void);      /* at work, or its changes not yet taken in */

/* toasts */
bool toast_moving(unsigned long now);   /* coming in or fading out */
void toast_frame(unsigned long now);    /* over the frame just drawn */
bool toast_up(void);                    /* one is showing */
void toast_clear(void);                 /* drop it without a fade */
int toast_tmo(int tmo, unsigned long now);  /* tmo, cut to its next edge */
void play_failed(bool reading);         /* the core would not start */

#endif /* SHELL_CHROME_H */
