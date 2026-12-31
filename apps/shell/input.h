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

/* the press, offered down the precedence */
void handle(long btn);

/* the browser's long presses let go: the core took the screen */
void press_reset(void);

/* what a press ends up doing, called from the loop and from each other */
void section_list(int e);           /* a home entry's level 0, in cols[0] */
bool section_waits(int e);      /* its list waits for the database's copy in RAM */
void home_refresh(void);            /* home's rows, counts and panels again */
void np_toggle(bool open);          /* Now Playing in or out */
bool effects_shown(void);           /* Audio Effects has the screen */
void seek_apply(void);              /* the lookup the wheel set */
void seek_wind(void);               /* PREV/NEXT held: wind on */
#ifdef HAVE_WHEEL_POSITION
void seek_wheel(void);              /* the wheel's absolute position */
#endif

#endif /* SHELL_INPUT_H */
