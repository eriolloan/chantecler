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

/* The Storage screen. A view of its own (V_STORAGE): handle() offers it
   the buttons while it is up, the scene draws it, and the main loop
   walks the disk for it a slice a pass (stor_walk). */

#ifndef _SHELL_DISKUSE_H_
#define _SHELL_DISKUSE_H_

#include "shell/views.h"

/* open it: the volume is read, the walk starts, the view transitions in */
void stor_enter(void);
/* the view: a short MENU leaves, the wheel and the keys are held off
   the list; its pass walks the disk a slice, up or under what covers
   it, and it moves while the kinds fade in */
extern const struct view stor_view;

#endif /* _SHELL_DISKUSE_H_ */
