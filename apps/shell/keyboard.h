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

#include "shell/views.h"

/* bytes of text the keyboard holds: what asks for a name sizes its own
   buffer on it */
#define KB_MAX      48

/* the ring's still coverage, computed once at boot (views_init) */
void kb_init(void);

/* the keyboard over the screen, text in it, selected when there is any
   (typing replaces it); done gets what was typed, and keeps the
   keyboard up returning false */
void kb_open(const char *title, const char *text,
             bool (*done)(const char *s));
/* true: the event is the tail of the hold that closed the keyboard, and
   the caller drops it */
bool kb_swallow(long base, bool rel, bool rep);
/* the view: every button is the keyboard's while it is up, over Now
   Playing and the quick screen too. Its pass lights the key under the
   thumb and makes a button held long enough act */
extern const struct view kb_view;

#endif /* _SHELL_KEYBOARD_H_ */
