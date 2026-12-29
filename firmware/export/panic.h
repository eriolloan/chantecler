/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2002 by wavey@wavey.org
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

#ifndef __PANIC_H__
#define __PANIC_H__

#include <stddef.h>
#include "config.h"
#include "gcc_extensions.h"

void panicf( const char *fmt, ... ) ATTRIBUTE_PRINTF(1, 2) NORETURN_ATTR;

/* a line of the panic or exception screen: drawn at line *line, which
   moves on, and kept where the target keeps a record */
void panic_putsf(int x, unsigned *line, const char *fmt, ...) ATTRIBUTE_PRINTF(3, 4);

#ifdef HAVE_PANIC_RECORD
/* an exception's screen starts a record of its own */
void panic_record_begin(void);
/* what is worth reading later with nothing failing yet (a stall, stall.h):
   the record holds it alone, from an interrupt handler too, and a
   failure after it adds its lines. Not once a failure has the record. */
void panic_record_note(const char *text, size_t len);
/* the record left before this start, or noted since, once: its length,
   0 if none */
size_t panic_record_take(const char **text);
#else
static inline void panic_record_begin(void) {}
#endif

#endif /* __PANIC_H__ */
