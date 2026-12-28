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

/* Episodes and books marked played or unplayed this session. A mark
   stands in for the database's answer until the episode plays again: the
   database takes a write when the disk next idles, and read back before
   that it gives the old state.
   A mark's writes are owed first and leave with the main loop
   (ep_marks_step): three a mark fill the database's queue in ten, and
   the eleventh waited on its flush with the button that asked. */

#include "plugin.h"
#include "tagcache.h"
#include "shell/marks.h"

#define EP_MARKS 512    /* a book's files, a show's episodes, all at once */
#define EP_WRITES 3     /* database writes a mark makes */
/* gone: dropped with its write still owed, kept for that alone */
static struct { int idx; bool played, owed, gone; } ep_marks[EP_MARKS];
static int ep_nmarks;
static int ep_owed;     /* marks not written yet */

static int ep_mark_find(int idx)
{
    for (int i = 0; i < MIN(ep_nmarks, EP_MARKS); i++)
        if (ep_marks[i].idx == idx)
            return i;
    return -1;
}

static void ep_mark_write(int m)
{
    int idx = ep_marks[m].idx;
    ep_marks[m].owed = false;
    ep_owed--;
    tagcache_update_numeric(idx, tag_playcount, ep_marks[m].played);
    tagcache_update_numeric(idx, tag_lastelapsed, 0);
    tagcache_update_numeric(idx, tag_lastoffset, 0);
    if (ep_marks[m].gone)
    {
        ep_marks[m].gone = false;
        ep_marks[m].idx = -1;
    }
}

void ep_mark_set(int idx, bool played)
{
    int m = ep_mark_find(idx);
    if (m < 0)
    {
        m = ep_nmarks++ % EP_MARKS;
        if (ep_marks[m].owed)       /* more owed than marks kept: its turn */
            ep_mark_write(m);
    }
    ep_marks[m].idx = idx;
    ep_marks[m].played = played;
    ep_marks[m].gone = false;
    if (!ep_marks[m].owed)
    {
        ep_marks[m].owed = true;
        ep_owed++;
    }
}

int ep_mark_get(int idx)
{
    int m = ep_mark_find(idx);
    return m < 0 || ep_marks[m].gone ? -1 : ep_marks[m].played;
}

void ep_mark_drop(int idx)
{
    int m = ep_mark_find(idx);
    if (m < 0)
        return;
    /* what the user said is written all the same, as it was when the
       write left with the button */
    if (ep_marks[m].owed)
        ep_marks[m].gone = true;
    else
        ep_marks[m].idx = -1;
}

bool ep_marks_step(void)
{
    if (!ep_owed)
        return false;
    for (int m = 0; ep_owed && m < EP_MARKS; m++)
    {
        if (!ep_marks[m].owed)
            continue;
        if (!tagcache_commands_room(EP_WRITES))
            return true;
        ep_mark_write(m);
    }
    /* the last one handed over: on the disk now. Left to the disk's
       next idle, a reset by hand before it loses what was just asked. */
    tagcache_commands_write();
    return false;
}

void ep_marks_flush(void)
{
    for (int m = 0; ep_owed && m < EP_MARKS; m++)
    {
        if (!ep_marks[m].owed)
            continue;
        /* never a wait on the database's thread: with a host on the
           cable it sits out the visit, its queue left as it is */
        if (!tagcache_commands_make_room(EP_WRITES))
            break;
        ep_mark_write(m);
    }
}
