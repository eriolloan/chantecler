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

#ifndef SHELL_ROWS_H
#define SHELL_ROWS_H

/* Rows and the column that stacks them. Shared between the shell's
   files; not part of the core contract (that is shell.h). */

#include "shell/shell_internal.h"

struct slotpos;

/* kib in MB under a GB, then in GB, one decimal under 100 */
void fmt_size(char *buf, size_t n, unsigned long kib);

/* About's rows: their values as of this frame. The storage numbers are
   read as General opens; the battery and version are read here. */
extern unsigned long info_free_kib, info_size_kib;
const char *info_value(int id, char *buf, size_t n);

/* where a row's top edge lands: the slot, how much stands above it, and
   the scroll between row a (height ha, gap ga) and the next (hb) */
int slot_top(const struct slotpos *s, int above, int f, int ha, int hb, int ga);

/* how far row r is into the stagger that brings a list in, 0..256 */
int stagger_p(int st_ms, int st_step, int r);

/* a row's check mark in Add Tracks: none, or what its tracks are */
enum { CK_NONE = -1, CK_OFF, CK_ON, CK_PART };
int row_check(const struct column *c, int k);

/* a list, from slot sa to slot sb at mix p; st_ms times the stagger */
void draw_column(struct column *c, const struct slotpos *sa,
                 const struct slotpos *sb, int p, int act, int alpha,
                 int st_ms, int st_step);

/* a folder's stack of covers, behind and in front of its label */
void draw_stack_back(int x, int y, uint32_t key, uint32_t ukey, const char *file,
                     int lines, int alpha);
void draw_stack_front(int x, int y, bool back, uint32_t key, uint32_t ukey,
                      const char *file, int lines, int alpha);

/* the focused list at rest, nothing over it: its text may scroll */
bool row_scrolls(const struct column *c);

#endif /* SHELL_ROWS_H */
