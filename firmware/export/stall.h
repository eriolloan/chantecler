/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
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

#ifndef __STALL_H__
#define __STALL_H__

#include <stdbool.h>
#include "config.h"

/* The stall record. The interface's thread reads the button queue at every
   pass of whatever loop it is in; kept away from it for fifteen seconds,
   no key and no event is answered, a host on the cable included. Nothing
   panics: where every thread stands is noted in the record a panic's
   screen is kept in (panic.h), for the next start to find after a reset,
   or for the interface to save if the stall ends. A wait for a key is not
   a stall, however long. */
#ifdef HAVE_PANIC_RECORD
/* the interface is up: watched from here on */
void stall_watch(void);
/* the button queue's reader: here for a key; `waiting`, in the wait for
   one */
void stall_keys(bool waiting);
/* the tick's look at it, from the interrupt */
void stall_tick(void);
/* a stall on record that ended: the seconds it lasted, once; 0, none */
int stall_over(void);
#else
static inline void stall_watch(void) {}
static inline void stall_keys(bool waiting) { (void)waiting; }
static inline void stall_tick(void) {}
static inline int stall_over(void) { return 0; }
#endif

#endif /* __STALL_H__ */
