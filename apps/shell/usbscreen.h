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

/* The full-screen states the interface draws with the browser out of the
   way. The core's own entry points for them are in shell.h; these are
   what the interface's files call. */

#ifndef _SHELL_USBSCREEN_H_
#define _SHELL_USBSCREEN_H_

/* the mock-ups' battery, 96x52: the charging screen's place for it, and
   the empty-battery screen's */
#define BATT_X      118
#define BATT_Y      62

/* the title and a subtitle centred, the charging and empty screens' */
void big_title(int f, const char *s, int y, unsigned c);
/* General's Rebuild Library: the screen is held while the core builds */
void lib_rebuild(void);
/* turned off with power in: the iPod stays up on this screen */
void charge_screen(void);
/* the restart prompt was answered Later: draw the frame under it once */
bool upd_later_taken(void);

#endif /* _SHELL_USBSCREEN_H_ */
