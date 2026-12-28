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

#ifndef _SHELL_DRIVE_H_
#define _SHELL_DRIVE_H_

/* The drive's power, as the interface asks for it. Whether a background
   read may go now, the wake when it may not, and the wait for the
   database's copy in RAM. The loader thread makes the wake; nothing
   here draws or reads the interface's state. */

#include <stdbool.h>

/* the drive is up, for a read the loop makes in the background (a
   panels' walk, home's counts, a row's name). Down, the loader thread
   is asked to wake it and false is returned: the read waits for a
   later pass. */
bool disk_up(void);
/* the user is back at the player (a button, the hold switch let go):
   the drive's wake starts now, and it is kept up while they press */
void disk_for_user(void);
/* the database's copy in RAM is on its way (boot, USB just gone, a
   rebuild): a read of the database waits it out, a minute at most */
bool ram_coming(void);
/* the loader thread's job: make the wake asked for; true when one was */
bool drive_wake_job(void);

#endif /* _SHELL_DRIVE_H_ */
