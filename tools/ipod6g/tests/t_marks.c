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

/* Played marks and the writes they owe the database. A bug in here is a
   button that waits on the database's queue (seconds, on a long show),
   or a mark the database never hears of.
 *
 * uses: marks.c
 */

#include "plugin.h"
#include "tagcache.h"
#include "shell/marks.h"
#include "fake.h"

/* the loop's passes until nothing is owed, the queue flushed between
   two as the database's thread does once asked; how many it took */
static int drain(void)
{
    int passes = 1;
    while (ep_marks_step())
    {
        if (fake_db_wakes)
            fake_db_queued = fake_db_wakes = 0;
        if (++passes > 1000)
            break;
    }
    return passes;
}

static void run(void)
{
    CASE("a show marked: no write with the button, none that waits after");
    for (int i = 0; i < 40; i++)
        ep_mark_set(100 + i, true);
    CHECK_INT(fake_db_writes, 0);
    CHECK_INT(ep_mark_get(100), 1);
    CHECK_INT(ep_mark_get(139), 1);
    CHECK(ep_marks_step());
    CHECK_INT(fake_db_writes, 31);      /* one a mark: what the queue takes */
    CHECK(ep_marks_step());
    CHECK_INT(fake_db_writes, 31);      /* full: nothing until its flush */
    CHECK(fake_db_wakes > 0);           /* which was asked for */
    CHECK_INT(fake_db_writeouts, 0);    /* marks left: the queue's own flushes */
    drain();
    CHECK_INT(fake_db_writes, 40);
    CHECK_INT(fake_db_waits, 0);
    /* the last one handed over: on the disk now, not at its next idle,
       which a reset before then would lose */
    CHECK_INT(fake_db_writeouts, 1);
    CHECK(!ep_marks_step());
    CHECK_INT(fake_db_writes, 40);      /* written once */
    CHECK_INT(fake_db_writeouts, 1);    /* asked once */

    CASE("marked back before its write left: one write, the last word");
    ep_mark_set(200, true);
    ep_mark_set(200, false);
    drain();
    CHECK_INT(fake_db_writes, 1);
    CHECK_INT(fake_db_last[0], 200);
    CHECK_INT(fake_db_last[2], 0);
    CHECK_INT(ep_mark_get(200), 0);
    ep_mark_set(200, true);             /* and again once written */
    drain();
    CHECK_INT(fake_db_writes, 2);
    CHECK_INT(fake_db_last[2], 1);

    CASE("the queue partly taken by others: only what fits");
    fake_db_queued = FAKE_DB_QUEUE - 1;
    ep_mark_set(300, true);
    ep_mark_set(301, true);
    CHECK(ep_marks_step());
    CHECK_INT(fake_db_writes, 1);
    CHECK_INT(fake_db_waits, 0);
    drain();

    CASE("heard again: the mark no longer shows, its write leaves all the same");
    ep_mark_set(400, false);
    ep_mark_drop(400);
    CHECK_INT(ep_mark_get(400), -1);
    drain();
    CHECK_INT(fake_db_writes, 1);
    CHECK_INT(fake_db_last[0], 400);
    CHECK_INT(ep_mark_get(400), -1);
    ep_mark_set(400, true);             /* marked again: it shows again */
    CHECK_INT(ep_mark_get(400), 1);
    drain();
    CHECK_INT(fake_db_writes, 2);
    ep_mark_drop(400);                  /* written already: nothing more leaves */
    CHECK(!ep_marks_step());
    CHECK_INT(fake_db_writes, 2);

    CASE("the disk or the power going: all of them, none waiting on the database's thread");
    for (int i = 0; i < 40; i++)
        ep_mark_set(500 + i, true);
    ep_marks_flush();
    CHECK_INT(fake_db_writes, 40);
    CHECK_INT(fake_db_waits, 0);        /* it may be gone: a host has the cable */
    CHECK(!ep_marks_step());

    CASE("the same under a commit: what fits leaves, the rest stays owed");
    fake_db_commit = true;
    for (int i = 0; i < 40; i++)
        ep_mark_set(600 + i, true);
    ep_marks_flush();
    CHECK_INT(fake_db_writes, 31);
    CHECK_INT(fake_db_waits, 0);
    CHECK(ep_marks_step());
    fake_db_commit = false;
    drain();
    CHECK_INT(fake_db_writes, 40);

    CASE("more marks than are kept: the oldest written, none lost");
    for (int i = 0; i < 600; i++)
        ep_mark_set(1000 + i, true);
    drain();
    CHECK_INT(fake_db_writes, 600);
    CHECK_INT(ep_mark_get(1599), 1);
}

int main(void)
{
    return fake_main("marks", run);
}
