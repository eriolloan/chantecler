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

/* The Equalizer. A view of its own (V_EQ), opened from Settings or from
   the quick screen: handle() offers it the buttons while it is up, the
   scene draws it, and the main loop asks whether it still moves. */

#ifndef _SHELL_EQ_H_
#define _SHELL_EQ_H_

/* the preset the core's settings are, for a row's value */
const char *eq_name(void);
/* capture, then open it from Settings */
void eq_enter(void);
/* open it from the quick screen's Audio Effects, remembering what was
   under the quick screen; the caller captures and clears the flags */
void eq_enter_from_qs(bool np, bool q, bool home, int view);
/* the wheel, SELECT, PREV / NEXT and a short MENU are the screen's */
bool eq_handle(long b);
/* the curve, the list or Custom's sliders are still moving */
bool eq_moving(void);
/* dx: the view's own slide, alpha: 0..256 */
void draw_eq(int dx, int alpha);

#endif /* _SHELL_EQ_H_ */
