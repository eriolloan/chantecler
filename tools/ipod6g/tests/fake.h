/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2026 by the Rockbox iPod 6G fork
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY
 * OF ANY KIND, either express or implied.
 *
 ****************************************************************************/

#ifndef SHELL_TESTS_FAKE_H
#define SHELL_TESTS_FAKE_H

#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

/* ---------- what the fake shell lets a test see ---------- */

struct fake_toast {
    int n;                  /* how many were shown */
    int kind, icon;
    char title[64], sub[128];
};
extern struct fake_toast fake_toast;
void fake_toast_reset(void);
void fake_arena_reset(void);

/* ---------- the queue the core holds, its database, the drive ---------- */

/* a track of the playlist; cached: the core has its name in RAM, and
   reading it takes no read of the playlist's file */
struct fake_track { const char *path; bool cached; };
/* a file the database knows, under the path it wrote */
struct fake_entry { const char *path, *title, *artist; };
/* none of either until a test sets them: nothing plays, no file is known */
extern const struct fake_track *fake_queue;
extern int fake_queue_n;
extern int fake_queue_at;       /* the one that plays, from 0 */
extern const struct fake_entry *fake_db;
extern int fake_db_n;
extern bool fake_db_ram;        /* the database's copy is in RAM */
extern bool fake_db_commit;     /* a commit holds the database */
extern bool fake_drive_up;
/* the clock is the core's current_tick, 10 ms a tick */
extern int fake_read_ticks;     /* what a read of the playlist's file costs */
extern bool fake_rename_stops;  /* a rename is refused: what the disk holds
                                   then is what a power cut there leaves */
extern bool fake_close_fails;   /* a close says the file did not make it */
extern int fake_read_stops;     /* the read that many from now fails */
/* what the code under test asked for */
extern int fake_file_reads;     /* names read from the playlist's file */
extern int fake_drive_asks;     /* the drive asked for while down */
extern int fake_db_passes;      /* searches over every path */
extern int fake_db_disk_finds;  /* paths looked up with the copy out: the
                                   real thing reads the whole tag for one */
/* the database's command queue: writes taken in, never flushed until a
   test empties it; one asked with no room left would have waited */
#define FAKE_DB_QUEUE 31
extern int fake_db_queued;      /* writes in the queue */
extern int fake_db_writes;      /* writes taken in since the reset */
extern int fake_db_waits;       /* writes that found the queue full */
extern int fake_db_wakes;       /* flushes asked for */
extern int fake_db_writeouts;   /* the queue asked written out now */
extern long fake_db_last[3];    /* the last write: entry, tag, value */
/* all of the above as a test finds them at its start */
void fake_world_reset(void);

/* ---------- saying what passed ---------- */

extern int fake_fails, fake_cases, fake_reads;
extern const char *fake_case;

#define CASE(name)  do { \
        fake_case = (name); \
        fake_cases++; \
        fake_toast_reset(); \
        fake_arena_reset(); \
        fake_world_reset(); \
    } while (0)

#define CHECK(cond) do { \
        if (!(cond)) { \
            fake_fails++; \
            printf("  FAIL %s: %s (line %d)\n", fake_case, #cond, __LINE__); \
        } \
    } while (0)

/* the same, saying what the two sides were */
#define CHECK_INT(got, want) do { \
        long g_ = (long)(got), w_ = (long)(want); \
        if (g_ != w_) { \
            fake_fails++; \
            printf("  FAIL %s: %s is %ld, not %ld (line %d)\n", \
                   fake_case, #got, g_, w_, __LINE__); \
        } \
    } while (0)

#define CHECK_STR(got, want) do { \
        const char *g_ = (got), *w_ = (want); \
        if (!g_ || strcmp(g_, w_)) { \
            fake_fails++; \
            printf("  FAIL %s: %s is \"%s\", not \"%s\" (line %d)\n", \
                   fake_case, #got, g_ ? g_ : "(null)", w_, __LINE__); \
        } \
    } while (0)

/* ---------- files a test owns ---------- */

/* a folder of its own, emptied; the path stays valid until the next call */
const char *fake_dir(void);
/* the same folder as it stands, nothing wiped (fake_tr's) */
const char *fake_dir_quiet(void);
/* a device path (/.rockbox/...) as the test's folder holds it */
const char *fake_tr(const char *path);
/* name written with text, under fake_dir(); the whole path returned */
const char *fake_file(const char *name, const char *text);
/* that file given the date t: the host's clock gives two files written
   in one test the same one */
void fake_dated(const char *name, long t);
/* what is in name now, up to 64 KB, NUL-terminated */
const char *fake_read(const char *name);

int fake_main(const char *what, void (*run)(void));

#endif
