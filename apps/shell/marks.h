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

#ifndef SHELL_MARKS_H
#define SHELL_MARKS_H

/* Played marks: what the user said of an episode or a book's file this
   session, ahead of the database. */

#include <stdbool.h>

/* a database entry marked played or unplayed: kept as a mark the loads
   read until the episode plays again, the write itself owed */
void ep_mark_set(int idx, bool played);
/* an entry's mark: 1 played, 0 unplayed, -1 none */
int ep_mark_get(int idx);
/* heard again: playback has the say, the mark shows no more; a write it
   still owes leaves all the same */
void ep_mark_drop(int idx);
/* the writes owed, as many as the database's queue takes without a
   wait: every pass of the main loop. True while some are left; with the
   last, the database is asked to write them out now. */
bool ep_marks_step(void);
/* all of them now, the database's queue written out from here as it
   fills: before the disk or the power goes. Under a commit, those the
   queue has no room for stay owed. */
void ep_marks_flush(void);

#endif
