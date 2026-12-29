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

/* Up next's rows, named by the main loop. What is tested is what the
   device cannot be made to show on demand and the simulator not at all:
   a drive that is slow, or down, and a database whose copy is out. A
   bug in here is a frozen screen, or a list that stays empty.
 *
 * uses: queue.c playlists.c
 */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/loaders.h"
#include "shell/playlists.h"
#include "shell/queue.h"
#include "shell/stats.h"
#include "shell/widgets.h"
#include "fake.h"

/* ---------- the shell around queue.c ---------- */

struct shell_ui ui;
struct column bcol;
struct arena barena;
struct queue_stat queue_stat;
static bool moving;         /* the list is on its way to its selection */
static bool copy_coming;    /* the database's copy is wanted and not in yet */

bool col_moving(const struct column *c) { (void)c; return moving; }
bool ram_coming(void) { return copy_coming && !fake_db_ram; }
int book_live_at(struct column *c, const struct mp3entry *cur)
{
    (void)c; (void)cur;
    return -1;
}
struct mp3entry *playing_id3(void) { return NULL; }
void tw_set(struct tween *t, int v) { (void)t; (void)v; }
void seek_cancel(void) {}
void go(int kind, const char *what) { (void)kind; (void)what; }
void book_start(int k, bool anim) { (void)k; (void)anim; }

/* ---------- a queue of n tracks, and the database that knows them ---------- */

#define TRACKS  80
#define BUDGET  5000            /* us: half a tick of the fake's clock */
static char qmem[256 * 1024];
static char paths[TRACKS][64], known[TRACKS][64], titles[TRACKS][24];
static struct fake_track tracks[TRACKS];
static struct fake_entry entries[TRACKS];

/* n tracks, their names in RAM or on the drive; the database knows each
   under its path as written, its copy in RAM */
static void world(int n, bool cached)
{
    for (int i = 0; i < n; i++)
    {
        snprintf(paths[i], sizeof(paths[i]), "/Music/Band/Record/%02d Song %d.mp3", i + 1, i);
        strcpy(known[i], paths[i]);
        snprintf(titles[i], sizeof(titles[i]), "Title %d", i);
        tracks[i] = (struct fake_track){ paths[i], cached };
        entries[i] = (struct fake_entry){ known[i], titles[i], "Band" };
    }
    fake_queue = tracks;
    fake_queue_n = n;
    fake_db = entries;
    fake_db_n = n;
    fake_db_ram = true;
    qarena = (struct arena){ .base = qmem, .size = sizeof(qmem) };
    memset(&ui, 0, sizeof(ui));
    lift.c = NULL;
    moving = copy_coming = false;
}

/* Up next open on row sel */
static void open_at(int sel)
{
    CHECK(queue_load(sel));
    ui.q_open = true;
}

/* how many of the rows are read */
static int read_rows(void)
{
    int n = 0;
    for (int i = 0; i < qcol.count; i++)
        n += qcol.items[i].name != NULL;
    return n;
}

static void t_ram(void)
{
    CASE("names in RAM: every row within reach in one pass, none from the drive");
    world(TRACKS, true);
    open_at(0);
    CHECK_INT(queue_step(BUDGET), QS_NAMED);
    CHECK_STR(qcol.items[0].name, "Title 0");
    CHECK_STR(qcol.items[0].sub, "Band");
    CHECK_STR(qcol.items[0].file, paths[0]);
    CHECK_STR(qcol.items[16].name, "Title 16");
    CHECK(!qcol.items[17].name);
    CHECK_INT(fake_file_reads, 0);
    CHECK_INT(fake_db_passes, 0);

    CASE("at rest and all named: a pass does nothing");
    world(TRACKS, true);
    open_at(0);
    queue_step(BUDGET);
    CHECK_INT(queue_step(BUDGET), 0);

    CASE("the wheel moves on: the rows it heads for are named before they show");
    world(TRACKS, true);
    open_at(0);
    queue_step(BUDGET);
    qcol.sel = 30;              /* the list itself still shows row 0 */
    moving = true;
    CHECK_INT(queue_step(BUDGET), QS_NAMED);
    CHECK_STR(qcol.items[30].name, "Title 30");
    CHECK_STR(qcol.items[46].name, "Title 46");

    CASE("closed: nothing is read");
    world(TRACKS, false);
    open_at(0);
    ui.q_open = false;
    CHECK_INT(queue_step(BUDGET), 0);
    CHECK_INT(read_rows(), 0);
    CHECK_INT(fake_file_reads, 0);
}

static void t_drive(void)
{
    CASE("names on a slow drive: one read a pass, the row that shows first");
    world(TRACKS, false);
    fake_read_ticks = 2;        /* 20 ms a read: four budgets */
    open_at(10);
    CHECK_INT(queue_step(BUDGET), QS_NAMED | QS_MORE);
    CHECK_INT(fake_file_reads, 1);
    CHECK_STR(qcol.items[10].name, "Title 10");
    CHECK_INT(read_rows(), 1);
    queue_step(BUDGET);
    CHECK_STR(qcol.items[11].name, "Title 11");
    queue_step(BUDGET);
    CHECK_STR(qcol.items[9].name, "Title 9");
    CHECK_INT(fake_file_reads, 3);

    CASE("names on a slow drive: what shows before what the wheel heads for");
    world(TRACKS, false);
    fake_read_ticks = 2;
    open_at(0);
    qcol.sel = 60;              /* the list itself still shows row 0 */
    moving = true;
    queue_step(BUDGET);
    CHECK_STR(qcol.items[0].name, "Title 0");
    CHECK(!qcol.items[60].name);

    CASE("names on a slow drive: all within reach in the end, each read once");
    world(TRACKS, false);
    fake_read_ticks = 2;
    open_at(10);
    int passes = 0;
    while (queue_step(BUDGET) & QS_MORE)
        if (++passes > 100)
            break;
    CHECK_INT(read_rows(), 27);         /* rows 0 to 26 */
    CHECK_INT(fake_file_reads, 27);
    CHECK_INT(passes, 27);

    CASE("names on a quick drive: as many a pass as the budget holds");
    world(TRACKS, false);
    open_at(10);                /* a read costs no tick */
    CHECK_INT(queue_step(BUDGET), QS_NAMED);
    CHECK_INT(fake_file_reads, 27);

    CASE("the drive down: no read, the drive asked for, the pass owed");
    world(TRACKS, false);
    fake_drive_up = false;
    open_at(10);
    CHECK_INT(queue_step(BUDGET), QS_MORE);
    CHECK_INT(fake_file_reads, 0);
    CHECK_INT(read_rows(), 0);
    CHECK(fake_drive_asks > 0);

    CASE("the drive down: the names in RAM are read all the same");
    world(TRACKS, false);
    tracks[10].cached = tracks[12].cached = true;
    fake_drive_up = false;
    open_at(10);
    CHECK_INT(queue_step(BUDGET), QS_NAMED | QS_MORE);
    CHECK_STR(qcol.items[10].name, "Title 10");
    CHECK_STR(qcol.items[12].name, "Title 12");
    CHECK_INT(read_rows(), 2);
    CHECK_INT(fake_file_reads, 0);

    CASE("the drive back up: the rows it kept are read");
    world(TRACKS, false);
    fake_drive_up = false;
    open_at(10);
    queue_step(BUDGET);
    fake_drive_up = true;
    CHECK_INT(queue_step(BUDGET), QS_NAMED);
    CHECK_INT(read_rows(), 27);
}

static void t_database(void)
{
    CASE("the database's copy on its way: file names, and nothing read off the drive");
    world(TRACKS, true);
    fake_db_ram = false;
    copy_coming = true;
    open_at(0);
    CHECK_INT(queue_step(BUDGET), QS_NAMED);
    CHECK_STR(qcol.items[3].name, "Song 3");
    CHECK(!qcol.items[3].sub);
    CHECK_INT(fake_db_disk_finds, 0);
    CHECK_INT(fake_db_passes, 0);

    CASE("the copy in: the rows that stood under file names get their titles");
    world(TRACKS, true);
    fake_db_ram = false;
    copy_coming = true;
    open_at(0);
    queue_step(BUDGET);
    fake_db_ram = true;
    CHECK_INT(queue_step(BUDGET), QS_NAMED);
    CHECK_STR(qcol.items[3].name, "Title 3");
    CHECK_STR(qcol.items[3].sub, "Band");
    CHECK_INT(fake_db_passes, 0);

    CASE("a commit holds the database: file names, and nothing asked of it");
    world(TRACKS, true);
    fake_db_commit = true;
    open_at(0);
    queue_step(BUDGET);
    CHECK_STR(qcol.items[3].name, "Song 3");
    CHECK_INT(fake_db_passes, 0);
    fake_db_commit = false;
    queue_step(BUDGET);
    CHECK_STR(qcol.items[3].name, "Title 3");

    CASE("no copy to wait for: one pass off the drive names the rows, none by path");
    world(TRACKS, true);
    fake_db_ram = false;
    open_at(0);
    CHECK_INT(queue_step(BUDGET), QS_NAMED);
    CHECK_STR(qcol.items[3].name, "Title 3");
    CHECK_STR(qcol.items[3].sub, "Band");
    CHECK_INT(fake_db_disk_finds, 0);
    queue_step(BUDGET);
    CHECK_INT(fake_db_passes, 1);

    CASE("no copy to wait for: no pass while the list moves");
    world(TRACKS, true);
    fake_db_ram = false;
    moving = true;
    open_at(0);
    queue_step(BUDGET);
    CHECK_STR(qcol.items[3].name, "Song 3");
    CHECK_INT(fake_db_passes, 0);

    CASE("no copy to wait for, the drive down: no pass, and the pass owed");
    world(TRACKS, true);
    fake_db_ram = false;
    fake_drive_up = false;
    open_at(0);
    CHECK_INT(queue_step(BUDGET), QS_NAMED | QS_MORE);
    CHECK_STR(qcol.items[3].name, "Song 3");
    CHECK_INT(fake_db_passes, 0);
    fake_drive_up = true;
    CHECK_INT(queue_step(BUDGET), QS_NAMED);
    CHECK_STR(qcol.items[3].name, "Title 3");

    CASE("a path in another case: not while the list moves");
    world(TRACKS, true);
    strcpy(known[3], "/Music/BAND/record/04 SONG 3.MP3");
    moving = true;
    open_at(0);
    queue_step(BUDGET);
    CHECK_STR(qcol.items[3].name, "Song 3");
    CHECK_INT(fake_db_passes, 0);

    CASE("a path in another case: found by one pass once the list rests");
    world(TRACKS, true);
    strcpy(known[3], "/Music/BAND/record/04 SONG 3.MP3");
    open_at(0);
    queue_step(BUDGET);
    CHECK_STR(qcol.items[3].name, "Title 3");
    CHECK_STR(qcol.items[2].name, "Title 2");
    CHECK_INT(fake_db_passes, 1);
    queue_step(BUDGET);
    queue_step(BUDGET);
    CHECK_INT(fake_db_passes, 1);

    CASE("a file the database does not know: its file's name, one pass, no more");
    world(TRACKS, true);
    strcpy(known[3], "/Music/Elsewhere/else.mp3");
    open_at(0);
    for (int i = 0; i < 5; i++)
        queue_step(BUDGET);
    CHECK_STR(qcol.items[3].name, "Song 3");
    CHECK_INT(fake_db_passes, 1);

    CASE("a track the playlist cannot name: a question mark, and the rest go on");
    world(TRACKS, true);
    open_at(0);
    fake_queue_n = 3;           /* the playlist shrank under the list */
    queue_step(BUDGET);
    CHECK_STR(qcol.items[2].name, "Title 2");
    CHECK_STR(qcol.items[3].name, "?");
    CHECK(!qcol.items[3].file);
}

static void t_memory(void)
{
    /* room for the rows and less than two reaches of the longest names:
       every pass finds the arena short */
    size_t small = TRACKS * sizeof(struct item) + 16 * 1024;

    CASE("a full arena: the names made so far go, those that show are made again");
    world(TRACKS, true);
    qarena.size = small;
    open_at(0);
    queue_step(BUDGET);
    CHECK_STR(qcol.items[0].name, "Title 0");
    qcol.sel = 70;
    qcol.pos = 70 * 256;
    queue_step(BUDGET);
    CHECK(!qcol.items[0].name);
    CHECK_STR(qcol.items[70].name, "Title 70");

    CASE("a full arena, a row lifted: the names made so far stay");
    world(TRACKS, true);
    qarena.size = small;
    open_at(0);
    queue_step(BUDGET);
    lift.c = &qcol;
    qcol.sel = 70;
    qcol.pos = 70 * 256;
    queue_step(BUDGET);
    CHECK_STR(qcol.items[0].name, "Title 0");
    CHECK_STR(qcol.items[70].name, "Title 70");
}

static void t_lift(void)
{
    CASE("a lifted row does not change places with one not read yet");
    world(TRACKS, false);
    fake_drive_up = false;      /* nothing gets read */
    tracks[4].cached = true;
    open_at(4);
    queue_step(BUDGET);
    lift_start(&qcol, 0);
    lift_step(1);
    CHECK_STR(qcol.items[4].name, "Title 4");
    CHECK(!qcol.items[5].name);

    CASE("a lifted row changes places with one that is read");
    world(TRACKS, true);
    open_at(4);
    queue_step(BUDGET);
    lift_start(&qcol, 0);
    lift_step(1);
    CHECK_STR(qcol.items[4].name, "Title 5");
    CHECK_STR(qcol.items[5].name, "Title 4");
}

/* a queue of more tracks than there is room for rows: 3 015 of them and
   1 958 rows on the device, where Up next opened on its last row under
   another track's name, nothing after it and the wheel held there */
static void t_window(void)
{
    size_t rows40 = 40 * (sizeof(struct item) + 48);

    CASE("more tracks than rows: it opens on the track playing, rows on both sides");
    world(TRACKS, true);
    qarena.size = rows40;
    fake_queue_at = 70;
    CHECK(queue_load(-1));
    ui.q_open = true;
    queue_step(BUDGET);
    CHECK_INT(qcol.count, 40);
    CHECK_STR(qcol.items[qcol.sel].file, paths[70]);
    CHECK(qcol.sel > 0 && qcol.sel < qcol.count - 1);
    CHECK_STR(qcol.items[qcol.sel + 1].file, paths[71]);
    CHECK_STR(qcol.items[qcol.sel - 1].file, paths[69]);
    CHECK_INT(queue_row_now(), qcol.sel);

    CASE("more tracks than rows: read again for a row, the rows stay the same tracks'");
    world(TRACKS, true);
    qarena.size = rows40;
    fake_queue_at = 70;
    CHECK(queue_load(-1));
    ui.q_open = true;
    int row = qcol.sel + 3;
    CHECK(queue_load(row));
    queue_step(BUDGET);
    CHECK_INT(qcol.sel, row);
    CHECK_STR(qcol.items[row].file, paths[73]);

    CASE("more tracks than rows: the track playing out of them is none of the rows");
    world(TRACKS, true);
    qarena.size = rows40;
    fake_queue_at = 70;
    CHECK(queue_load(-1));
    fake_queue_at = 5;          /* the core went back to the queue's head */
    CHECK_INT(queue_row_now(), -1);

    CASE("room for every track: row k is track k, as it was");
    world(TRACKS, true);
    fake_queue_at = 70;
    CHECK(queue_load(-1));
    ui.q_open = true;
    queue_step(BUDGET);
    CHECK_INT(qcol.count, TRACKS);
    CHECK_INT(qcol.sel, 70);
    CHECK_STR(qcol.items[70].file, paths[70]);
    CHECK_INT(queue_row_now(), 70);
}

static void run(void)
{
    t_window();
    t_ram();
    t_drive();
    t_database();
    t_memory();
    t_lift();
}

int main(void)
{
    return fake_main("queue", run);
}
