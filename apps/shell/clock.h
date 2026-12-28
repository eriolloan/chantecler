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

/* Time & Date, the clock screen. A view of its own (V_CLOCK): handle()
   offers it the buttons while it is up, the scene draws it, and the main
   loop asks whether it still moves. */

#ifndef _SHELL_CLOCK_H_
#define _SHELL_CLOCK_H_

#include "shell/views.h"

/* open it: the clock is read, the inputs are armed, the view transitions in */
void clk_enter(void);
/* the view: the wheel, SELECT, PREV / NEXT and a short MENU are its own;
   it moves while a tween or the confirmed numeral's fade runs */
extern const struct view clk_view;

#endif /* _SHELL_CLOCK_H_ */
