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

/* Legal Notices. A view of its own (V_LEGAL): handle() offers it the
   buttons while it is up, the scene draws it. */

#ifndef _SHELL_LEGAL_H_
#define _SHELL_LEGAL_H_

/* open it: the documents are read at the first open, the text starts at
   its top */
void legal_open(void);
/* a short MENU leaves, the wheel scrolls the text */
bool legal_handle(long b);
/* dx: the view's own slide, alpha: 0..256 */
void draw_legal(int dx, int alpha);

#endif /* _SHELL_LEGAL_H_ */
