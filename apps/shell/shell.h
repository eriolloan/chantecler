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

/* The interface, where it was left (home the first time), with Now
   Playing over it when asked and something plays. Returns the GO_TO_*
   screen of the root loop it hands over to. */
int shell_screen(bool now_playing);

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

#endif /* _SHELL_H_ */
