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

/* Home's Music panel: the grid of covers. */

#ifndef _SHELL_GRID_H_
#define _SHELL_GRID_H_

/* the cells' own size, as the pool's tiles are */
#define HG_CELL     HGP_S

/* a step of the drift and the flips; visible: the panel is on screen.
   *dirty is raised when the frame must be drawn again */
bool hg_step(bool visible, bool *dirty);
/* the panel is on screen: the drift wants its 25 Hz */
bool hg_showing(void);
/* a flip or the drift is under way: frames to draw */
bool hg_moving(void);
/* the grid in the panel at x0, dy px into its slide, at alpha */
void draw_hgrid(int x0, int dy, int a);

#endif /* _SHELL_GRID_H_ */
