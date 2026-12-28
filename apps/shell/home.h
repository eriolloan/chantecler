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

/* The home screen's drawing. Shared between the shell's files; not
   part of the core contract (that is shell.h). */

#include "shell/shell_internal.h"

extern bool title_morph;    /* this frame the selected label is the title's */

/* a count and its noun, "No albums", "1 album", "12 albums" */
void fmt_count(char *buf, size_t n, int v, const char *noun);

void draw_home(int dx, int alpha, int st_ms, int st_step);  /* its menu */
void draw_hpanel(int dx, int alpha);                        /* the panel beside it */

#endif /* SHELL_HOME_H */
