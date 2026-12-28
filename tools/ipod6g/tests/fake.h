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

/* ---------- saying what passed ---------- */

extern int fake_fails, fake_cases, fake_reads;
extern const char *fake_case;

#define CASE(name)  do { \
        fake_case = (name); \
        fake_cases++; \
        fake_toast_reset(); \
        fake_arena_reset(); \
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
/* name written with text, under fake_dir(); the whole path returned */
const char *fake_file(const char *name, const char *text);
/* what is in name now, up to 64 KB, NUL-terminated */
const char *fake_read(const char *name);

int fake_main(const char *what, void (*run)(void));

#endif
