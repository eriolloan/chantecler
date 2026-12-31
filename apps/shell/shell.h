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
#ifndef _SHELL_H_
#define _SHELL_H_

#include <stdbool.h>
#include <stdarg.h>
#include "gcc_extensions.h"

/* The core contract: everything the core calls of the interface. Until
   the interface is up, an entry that can decline does (false, or -1),
   and the core does its own. */

/* The interface, at home, with Now Playing over it when asked and
   something plays. It keeps the screen: it does not return. */
void shell_screen(bool now_playing) NORETURN_ATTR;

/* The USB screen, readied before the fonts close: false until the
   interface is up, then the core's is shown. Once acknowledged, show
   brings it in; stopped follows the host stopping the disk ("safely
   remove") and taking it back; the tick keeps the bar's clock and
   battery current; end once unplugged. */
bool shell_usb_begin(void);
void shell_usb_show(void);
void shell_usb_stopped(bool stopped);
void shell_usb_tick(void);
void shell_usb_end(void);

/* The core's splash and progress splash: under the boot logo first, as
   the boot status line, then as the interface's toasts once it is up;
   false only before shell_boot(). */
bool shell_splash(int ticks, long id, const char *fmt, va_list ap);
bool shell_splash_progress(int current, int total, const char *fmt, va_list ap);

/* The core shutting down: false until the interface is up, then its
   screen stays as it is and the backlight goes out, with nothing said. */
bool shell_shutdown(void);

/* The core about to save what it holds, the power going or a host taking
   the disk: the writes the interface still owes the database, ahead of
   the database's own. */
void shell_flush(void);

/* The boot screen, once the settings are read: the theme's ground and the
   logo in its accent, auto's variant by the clock. It stays until the
   interface draws. */
void shell_boot(void);

/* A new firmware on the disk: restart into it? -1: the interface is not up,
   the core asks; 0: later; 1: restart, ROLO showing its progress here. */
int shell_ask_restart(void);

#endif /* _SHELL_H_ */
