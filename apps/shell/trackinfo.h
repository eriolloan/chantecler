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

/* Track Info and Album Info. A view of its own (V_INFO), opened from
   the context menus: handle() offers it the buttons while it is up, over
   Now Playing too, and the scene draws it. */

#ifndef _SHELL_TRACKINFO_H_
#define _SHELL_TRACKINFO_H_

#include "shell/shell_internal.h"      /* struct column */
#include "shell/views.h"

/* open over the menu row k of c: an album's, a chapter's or a track's */
void info_open(const struct column *c, int k);
/* the view: a short MENU leaves, the wheel scrolls the rows; over Now
   Playing it keeps every button but that one */
extern const struct view info_view;

#endif /* _SHELL_TRACKINFO_H_ */
