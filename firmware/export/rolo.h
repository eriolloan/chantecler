/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2002 Randy D. Wood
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
#ifndef __ROLO_H__
#define __ROLO_H__

#if (CONFIG_PLATFORM & PLATFORM_NATIVE) || defined(BOOTFILE)
#define HAVE_ROLO
#endif

int rolo_load(const char* file);

/* When set, ROLO's steps are shown by it instead of ROLO's own lines:
   0 loading, 1 loaded, 2 storage flushed, 3 jumping */
extern void (*rolo_progress)(int step);

#ifdef CPU_PP
void rolo_restart_cop(void);
#endif

#endif
