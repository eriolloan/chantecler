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

/* The drive's power, as the interface asks for it. A read the main loop
   makes in the background waits for a drive that is up; the wake itself
   is the loader thread's wait, never the loop's. */

#include "plugin.h"
#include "storage.h"
#include "shell/shell_internal.h"
#include "shell/art.h"
#include "shell/stats.h"
#include "shell/drive.h"

/* the drive asked of the loader thread, for a read the loop owes
   (disk_up) or for the user who has just come back (disk_for_user); the
   simulator's has no power state */
#ifndef SIMULATOR
static unsigned char disk_wake_want;
#endif

/* the drive, for a read the loop makes in the background (a panels'
   walk, home's counts). Powered down, its wake is ata_power_up's settle
   delays, ~0.6 s in the thread whose read finds it so: three freezes of
   that length in a boot on device, each walk having waited for the
   drive to go down before it began. Down, the loader thread is asked
   to wake it and the read waits for a later pass. */
static bool disk_ask(int who)
{
#ifndef SIMULATOR
    if (art_tid && !storage_disk_is_active())
    {
        if (who == DW_USER || !disk_wake_want)
            disk_wake_want = who;
        art_poke();
        return false;
    }
#else
    (void)who;
#endif
    return true;
}

bool disk_up(void)
{
    return disk_ask(DW_LOOP);
}

/* the user back at the player (a button, the hold switch let go): what
   is pressed next reads the drive more often than not (a list, a queue,
   covers), and a drive that powered down behind a full audio buffer made
   that press wait its whole wake, 0.70 and 0.78 s measured on device. So
   the wake starts at the first sign, in the loader thread, and is under
   way or over when the read comes. Up, the drive is kept so while the
   buttons are in use, as the core's file browser and playing screen do. */
void disk_for_user(void)
{
    if (disk_ask(DW_USER))
        storage_spin();
}

/* the database read off the disk while its RAM copy is on its way
   (boot, USB just gone, a rebuild): slow, and it contends with the load
   itself. The copy is waited out, a minute at most each time it goes. */
bool ram_coming(void)
{
    static long since;          /* out since then; 0: in, or not wanted */
    if (!global_settings.tagcache_ram || tagcache_is_in_ram())
    {
        since = 0;
        return false;
    }
    if (!since)
        since = current_tick | 1;
    return TIME_BEFORE(current_tick, since + 60 * HZ);
}

/* the loader thread's part: the drive woken for the loop or the user.
   Its settle is that thread's wait, a sector read all it takes. True
   when a wake was asked for. */
bool drive_wake_job(void)
{
#ifndef SIMULATOR
    if (disk_wake_want)
    {
#ifdef MAX_VARIABLE_LOG_SECTOR
        static unsigned char sector[MAX_VARIABLE_LOG_SECTOR] STORAGE_ALIGN_ATTR;
#else
        static unsigned char sector[SECTOR_SIZE] STORAGE_ALIGN_ATTR;
#endif
        int who = disk_wake_want;
        disk_wake_want = 0;
        if (!storage_disk_is_active())
        {
            /* at the interface's priority, as a cover the screen waits
               for: the power-up yields for the drive too */
            art_what = "the drive's wake";
            art_urgent(true);
            storage_read_sectors(IF_MD(0,) 0, 1, sector);
            art_urgent(false);
            disk_wakes[who - 1]++;
        }
        return true;
    }
#endif
    return false;
}
