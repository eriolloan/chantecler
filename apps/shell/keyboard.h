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

/* The keyboard. A view of its own (V_KB), first in handle()'s order:
   what names a thing opens it (kb_open), the scene draws it, and the
   main loop steps its held keys and follows its wheel. */

#ifndef _SHELL_KEYBOARD_H_
#define _SHELL_KEYBOARD_H_

/* bytes of text the keyboard holds: what asks for a name sizes its own
   buffer on it */
#define KB_MAX      48

/* the keyboard over the screen, text in it, selected (typing replaces
   it) or not; done gets what was typed, and keeps the keyboard up
   returning false */
void kb_open(const char *title, const char *text, bool presel,
             bool (*done)(const char *s));
/* every button is the keyboard's while it is up */
bool kb_handle(long b);
/* a button held long enough acts, PREV / NEXT again while held; true
   while one is down */
bool kb_step(void);
/* true: the event is the tail of the hold that closed the keyboard, and
   the caller drops it */
bool kb_swallow(long base, bool rel, bool rep);
/* the thumb is on the wheel: the main loop follows it closely */
bool kb_following(void);
#ifdef HAVE_WHEEL_POSITION
/* the key under the thumb; true when the lit key changed */
bool kb_wheel(void);
#endif
/* dx: the view's own slide, alpha: 0..256 */
void draw_kb(int dx, int alpha);

#endif /* _SHELL_KEYBOARD_H_ */
