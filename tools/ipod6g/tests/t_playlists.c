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

/* The playlist logic, on the computer. A bug in here loses or spoils a
   playlist the user made, which is why it is tested first.
 *
 * uses: playlists.c
 */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/playlists.h"
#include "shell/keyboard.h"
#include "fake.h"

#include <fcntl.h>
#include <unistd.h>

/* ---------- a line as a path, the way the core reads it ---------- */

static const char *resolved(const char *dir, const char *line)
{
    static char in[MAX_PATH], out[MAX_PATH];
    strcpy(in, line);
    pl_resolve(dir, in, out, sizeof(out));
    return out;
}

static void t_resolve(void)
{
    CASE("resolve: relative to the playlist's folder");
    CHECK_STR(resolved("/Playlists", "a/b.mp3"), "/Playlists/a/b.mp3");

    CASE("resolve: an absolute line ignores the folder");
    CHECK_STR(resolved("/Playlists", "/Music/a.mp3"), "/Music/a.mp3");

    CASE("resolve: backslashes are separators");
    CHECK_STR(resolved("/P", "a\\b\\c.mp3"), "/P/a/b/c.mp3");

    CASE("resolve: a drive letter is dropped");
    CHECK_STR(resolved("/P", "C:\\Music\\a.mp3"), "/Music/a.mp3");
    CHECK_STR(resolved("/P", "d:/Music/a.mp3"), "/Music/a.mp3");

    CASE("resolve: trailing blanks are not part of the name");
    CHECK_STR(resolved("/P", "/Music/a.mp3  \t"), "/Music/a.mp3");

    CASE("resolve: . and .. are folded");
    CHECK_STR(resolved("/Music/Albums", "../Singles/a.mp3"), "/Music/Singles/a.mp3");
    CHECK_STR(resolved("/Music", "./a.mp3"), "/Music/a.mp3");
    CHECK_STR(resolved("/Music/A/B", "../../a.mp3"), "/Music/a.mp3");

    CASE("resolve: .. past the root stays at the root");
    CHECK_STR(resolved("/Music", "../../../a.mp3"), "/a.mp3");

    CASE("resolve: doubled separators are one");
    CHECK_STR(resolved("/Music", "a//b.mp3"), "/Music/a/b.mp3");

    CASE("resolve: nothing left is the root, not an empty string");
    CHECK_STR(resolved("/Music", ".."), "/");
}

/* ---------- counting a playlist's tracks, and where each line sits ---------- */

static int scanned(const char *text, int32_t *size)
{
    const char *path = fake_file("p.m3u8", text);
    int fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        CHECK(fd >= 0);
        return -2;
    }
    int n = pl_scan(fd, size);
    close(fd);
    return n;
}

/* the bytes pl_scan says track i spans, as a string */
static const char *span(const char *text, int i)
{
    static char out[512];
    int32_t size = 0;
    scanned(text, &size);
    int32_t from = pl_hs[i].h, to = pl_hs[i].i;
    if (from < 0 || to < from || to - from >= (int32_t)sizeof(out))
        return "(out of range)";
    memcpy(out, text + from, to - from);
    out[to - from] = '\0';
    return out;
}

static void t_scan(void)
{
    int32_t size = 0;

    CASE("scan: one track a line");
    CHECK_INT(scanned("/a.mp3\n/b.mp3\n/c.mp3\n", &size), 3);
    CHECK_INT(size, 21);

    CASE("scan: a last line without its break still counts");
    CHECK_INT(scanned("/a.mp3\n/b.mp3", &size), 2);

    CASE("scan: comments are not tracks");
    CHECK_INT(scanned("#EXTM3U\n/a.mp3\n#a note\n/b.mp3\n", &size), 2);

    CASE("scan: an empty file holds none");
    CHECK_INT(scanned("", &size), 0);
    CHECK_INT(size, 0);

    CASE("scan: a file of comments holds none");
    CHECK_INT(scanned("#EXTM3U\n#nothing else\n", &size), 0);

    CASE("scan: a BOM is not part of the first track");
    CHECK_INT(scanned("\xef\xbb\xbf/a.mp3\n/b.mp3\n", &size), 2);
    CHECK_STR(span("\xef\xbb\xbf/a.mp3\n/b.mp3\n", 0), "/a.mp3\n");

    CASE("scan: CRLF ends a line once");
    CHECK_INT(scanned("/a.mp3\r\n/b.mp3\r\n", &size), 2);
    CHECK_STR(span("/a.mp3\r\n/b.mp3\r\n", 0), "/a.mp3\r\n");

    CASE("scan: blank lines are not tracks");
    CHECK_INT(scanned("/a.mp3\n\n\n/b.mp3\n", &size), 2);

    /* the one that matters for removal: a track's span has to carry the
       #EXTINF written for it, or removing the track leaves its title
       behind and the next track wears it */
    CASE("scan: a track's span carries its own #EXTINF");
    CHECK_STR(span("#EXTM3U\n#EXTINF:1,A\n/a.mp3\n#EXTINF:2,B\n/b.mp3\n", 0),
              "#EXTINF:1,A\n/a.mp3\n");
    CHECK_STR(span("#EXTM3U\n#EXTINF:1,A\n/a.mp3\n#EXTINF:2,B\n/b.mp3\n", 1),
              "#EXTINF:2,B\n/b.mp3\n");

    CASE("scan: another comment between them is not the track's");
    CHECK_STR(span("#EXTINF:1,A\n#stray\n/a.mp3\n", 0), "/a.mp3\n");

    CASE("scan: #EXTINF is matched whatever its case, by its first 7 bytes");
    CHECK_STR(span("#extinf:1,A\n/a.mp3\n", 0), "#extinf:1,A\n/a.mp3\n");
    CHECK_STR(span("#EXTINFO:1,A\n/a.mp3\n", 0), "#EXTINFO:1,A\n/a.mp3\n");

    CASE("scan: a shorter comment is not #EXTINF");
    CHECK_STR(span("#EXTIN\n/a.mp3\n", 0), "/a.mp3\n");

    CASE("scan: the file's length counts every byte, tracks or not");
    CHECK_INT(scanned("#EXTM3U\n/a.mp3\n", &size), 1);
    CHECK_INT(size, 15);
}

/* ---------- bytes from one file to another ---------- */

static void t_copy(void)
{
    CASE("copy: a span lands as it was");
    const char *src = fake_file("in.txt", "0123456789");
    const char *dst = fake_file("out.txt", "");
    int in = open(src, O_RDONLY), out = open(dst, O_WRONLY | O_TRUNC);
    CHECK(pl_copy(in, out, 2, 6, false));
    close(in);
    close(out);
    CHECK_STR(fake_read("out.txt"), "2345");

    CASE("copy: nl adds a break only when one is missing");
    src = fake_file("in.txt", "a\nb");
    dst = fake_file("out.txt", "");
    in = open(src, O_RDONLY);
    out = open(dst, O_WRONLY | O_TRUNC);
    CHECK(pl_copy(in, out, 0, 2, true));    /* "a\n", already ended */
    CHECK(pl_copy(in, out, 2, 3, true));    /* "b", gets one */
    close(in);
    close(out);
    CHECK_STR(fake_read("out.txt"), "a\nb\n");

    CASE("copy: an empty span writes nothing");
    src = fake_file("in.txt", "abc");
    dst = fake_file("out.txt", "");
    in = open(src, O_RDONLY);
    out = open(dst, O_WRONLY | O_TRUNC);
    CHECK(pl_copy(in, out, 1, 1, false));
    close(in);
    close(out);
    CHECK_STR(fake_read("out.txt"), "");

    CASE("copy: a span longer than the buffer is whole");
    char big[2000];
    for (int i = 0; i < (int)sizeof(big) - 1; i++)
        big[i] = 'a' + i % 26;
    big[sizeof(big) - 1] = '\0';
    src = fake_file("in.txt", big);
    dst = fake_file("out.txt", "");
    in = open(src, O_RDONLY);
    out = open(dst, O_WRONLY | O_TRUNC);
    CHECK(pl_copy(in, out, 0, (int32_t)strlen(big), false));
    close(in);
    close(out);
    CHECK_STR(fake_read("out.txt"), big);
}

/* ---------- the playlist written again ---------- */

/* c holds n rows, row k pointing at track order[k] of the file */
static void rows_of(struct column *c, const int *order, int n)
{
    static struct item items[16];
    memset(c, 0, sizeof(*c));
    memset(items, 0, sizeof(items));
    for (int i = 0; i < n; i++)
        items[i].idx = order[i];
    c->items = items;
    c->count = n;
}

static void t_rewrite(void)
{
    const char *three = "#EXTM3U\n/a.mp3\n/b.mp3\n/c.mp3\n";
    struct column c;
    int keep[] = { 0, 1, 2 };

    CASE("rewrite: a track out, the others and the header as they were");
    fake_file("p.m3u8", three);
    snprintf(pl_file, sizeof(pl_file), "%s/p.m3u8", fake_dir());
    fake_file("p.m3u8", three);
    rows_of(&c, keep, 3);
    CHECK(pl_rewrite(&c, 1));
    CHECK_STR(fake_read("p.m3u8"), "#EXTM3U\n/a.mp3\n/c.mp3\n");

    CASE("rewrite: the first out");
    fake_file("p.m3u8", three);
    rows_of(&c, keep, 3);
    CHECK(pl_rewrite(&c, 0));
    CHECK_STR(fake_read("p.m3u8"), "#EXTM3U\n/b.mp3\n/c.mp3\n");

    CASE("rewrite: the last out");
    fake_file("p.m3u8", three);
    rows_of(&c, keep, 3);
    CHECK(pl_rewrite(&c, 2));
    CHECK_STR(fake_read("p.m3u8"), "#EXTM3U\n/a.mp3\n/b.mp3\n");

    CASE("rewrite: a removed track takes its #EXTINF with it");
    fake_file("p.m3u8", "#EXTM3U\n#EXTINF:1,A\n/a.mp3\n#EXTINF:2,B\n/b.mp3\n");
    rows_of(&c, keep, 2);
    CHECK(pl_rewrite(&c, 0));
    CHECK_STR(fake_read("p.m3u8"), "#EXTM3U\n#EXTINF:2,B\n/b.mp3\n");

    CASE("rewrite: rows reordered, the file follows");
    fake_file("p.m3u8", three);
    int moved[] = { 2, 0, 1 };
    rows_of(&c, moved, 3);
    CHECK(pl_rewrite(&c, -1));
    CHECK_STR(fake_read("p.m3u8"), "#EXTM3U\n/c.mp3\n/a.mp3\n/b.mp3\n");

    CASE("rewrite: nothing dropped leaves the file as it was");
    fake_file("p.m3u8", three);
    rows_of(&c, keep, 3);
    CHECK(pl_rewrite(&c, -1));
    CHECK_STR(fake_read("p.m3u8"), three);

    CASE("rewrite: a file with more tracks than rows keeps the extra ones");
    fake_file("p.m3u8", three);
    rows_of(&c, keep, 2);       /* only two rows read so far */
    CHECK(pl_rewrite(&c, 0));
    CHECK_STR(fake_read("p.m3u8"), "#EXTM3U\n/b.mp3\n/c.mp3\n");

    CASE("rewrite: fewer tracks than rows is a changed file, refused");
    fake_file("p.m3u8", "/a.mp3\n");
    rows_of(&c, keep, 3);
    CHECK(!pl_rewrite(&c, 0));
    CHECK_STR(fake_read("p.m3u8"), "/a.mp3\n");

    CASE("rewrite: a last line without a break gets one");
    fake_file("p.m3u8", "/a.mp3\n/b.mp3");
    rows_of(&c, keep, 2);
    CHECK(pl_rewrite(&c, 0));
    CHECK_STR(fake_read("p.m3u8"), "/b.mp3\n");

    CASE("rewrite: what follows the last track is kept");
    fake_file("p.m3u8", "/a.mp3\n/b.mp3\n#the end\n");
    rows_of(&c, keep, 2);
    CHECK(pl_rewrite(&c, 0));
    CHECK_STR(fake_read("p.m3u8"), "/b.mp3\n#the end\n");

    CASE("rewrite: the rows checked go, the others stay");
    fake_file("p.m3u8", "#EXTM3U\n/a.mp3\n/b.mp3\n/c.mp3\n");
    rows_of(&c, keep, 3);
    psel_start(3);
    psel_set(0, true);
    psel_set(2, true);
    CHECK(pl_rewrite(&c, DROP_SEL));
    CHECK_STR(fake_read("p.m3u8"), "#EXTM3U\n/b.mp3\n");

    CASE("rewrite: none checked takes none");
    fake_file("p.m3u8", three);
    rows_of(&c, keep, 3);
    psel_start(3);
    CHECK(pl_rewrite(&c, DROP_SEL));
    CHECK_STR(fake_read("p.m3u8"), three);

    CASE("rewrite: no temporary file is left behind");
    char tmp[MAX_PATH];
    snprintf(tmp, sizeof(tmp), "p.m3u8.tmp");
    CHECK(fake_read(tmp) == NULL);

    CASE("rewrite: stopped at its last step, the playlist is still there");
    fake_file("p.m3u8", three);
    rows_of(&c, keep, 3);
    fake_rename_stops = true;
    CHECK(!pl_rewrite(&c, 1));
    CHECK_STR(fake_read("p.m3u8"), three);
    CHECK(fake_read(tmp) == NULL);

    CASE("rewrite: a missing file is refused, not made");
    snprintf(pl_file, sizeof(pl_file), "%s/gone.m3u8", fake_dir());
    rows_of(&c, keep, 1);
    CHECK(!pl_rewrite(&c, 0));
    CHECK(fake_read("gone.m3u8") == NULL);
}

/* ---------- what a track is called when nothing is tagged ---------- */

static void t_pretty(void)
{
    struct arena a;
    memset(&a, 0, sizeof(a));

    CASE("pretty: the folder and the extension go");
    CHECK_STR(pl_pretty(&a, "/Music/A/b.mp3"), "b");

    CASE("pretty: a leading track number goes");
    CHECK_STR(pl_pretty(&a, "/M/03 Song.mp3"), "Song");
    CHECK_STR(pl_pretty(&a, "/M/03-Song.mp3"), "Song");
    CHECK_STR(pl_pretty(&a, "/M/03_Song.mp3"), "Song");
    CHECK_STR(pl_pretty(&a, "/M/03.Song.mp3"), "Song");

    CASE("pretty: a disc and a track number both go");
    CHECK_STR(pl_pretty(&a, "/M/1-03 Song.mp3"), "Song");

    CASE("pretty: underscores read as spaces");
    CHECK_STR(pl_pretty(&a, "/M/A_Song_Here.mp3"), "A Song Here");

    CASE("pretty: a number that is the whole name stays");
    CHECK_STR(pl_pretty(&a, "/M/1979.mp3"), "1979");

    CASE("pretty: four digits are not a track number");
    CHECK_STR(pl_pretty(&a, "/M/1979 Song.mp3"), "1979 Song");

    CASE("pretty: a name that needs nothing is the file's own");
    CHECK_STR(pl_pretty(&a, "/M/Song.mp3"), "Song");

    CASE("pretty: a dotfile keeps its name");
    CHECK_STR(pl_pretty(&a, "/M/.hidden"), ".hidden");
}

/* ---------- a name a file can have ---------- */

static void t_names(void)
{
    CASE("name: a plain one is fine");
    CHECK(pl_name_ok("Road trip"));

    CASE("name: empty is not");
    CHECK(!pl_name_ok(""));
    CHECK(!pl_name_ok(NULL));

    CASE("name: a leading dot is not");
    CHECK(!pl_name_ok(".hidden"));

    CASE("name: a separator or a wildcard is not");
    CHECK(!pl_name_ok("a/b"));
    CHECK(!pl_name_ok("a\\b"));
    CHECK(!pl_name_ok("a:b"));
    CHECK(!pl_name_ok("a*b"));
    CHECK(!pl_name_ok("a?b"));
    CHECK(!pl_name_ok("a\"b"));
    CHECK(!pl_name_ok("a<b"));
    CHECK(!pl_name_ok("a>b"));
    CHECK(!pl_name_ok("a|b"));

    CASE("name: longer than the keyboard shows is not");
    char long_name[KB_MAX + 2];
    memset(long_name, 'a', sizeof(long_name) - 1);
    long_name[sizeof(long_name) - 1] = '\0';
    CHECK(!pl_name_ok(long_name));
    long_name[KB_MAX] = '\0';
    CHECK(pl_name_ok(long_name));

    char name[KB_MAX + 1];

    CASE("trim: blanks at either end go");
    CHECK(pl_trim("  Road trip  ", name));
    CHECK_STR(name, "Road trip");

    CASE("trim: a name that is only blanks is empty, and said so later");
    CHECK(pl_trim("   ", name));
    CHECK_STR(name, "");

    CASE("trim: a dot after the blanks is still a dot");
    CHECK(!pl_trim("  .hidden", name));
    CHECK_INT(fake_toast.n, 1);
    CHECK_STR(fake_toast.title, "Can't start with a dot");
}

/* ---------- tracks added to a playlist ---------- */

static const char *added[8];
static const char *added_at(int i) { return added[i]; }

static void t_append(void)
{
    int dup = 0;
    snprintf(pl_file, sizeof(pl_file), "%s/p.m3u8", fake_dir());

    CASE("append: tracks land at the end, one a line");
    const char *path = fake_file("p.m3u8", "/Music/a.mp3\n");
    added[0] = "/Music/b.mp3";
    added[1] = "/Music/c.mp3";
    CHECK_INT(pl_append(path, 2, added_at, &dup), 2);
    CHECK_INT(dup, 0);
    CHECK_STR(fake_read("p.m3u8"), "/Music/a.mp3\n/Music/b.mp3\n/Music/c.mp3\n");

    CASE("append: one already there is counted, not written again");
    path = fake_file("p.m3u8", "/Music/a.mp3\n/Music/b.mp3\n");
    added[0] = "/Music/b.mp3";
    added[1] = "/Music/c.mp3";
    CHECK_INT(pl_append(path, 2, added_at, &dup), 1);
    CHECK_INT(dup, 1);
    CHECK_STR(fake_read("p.m3u8"), "/Music/a.mp3\n/Music/b.mp3\n/Music/c.mp3\n");

    CASE("append: a file without a last break gets one first");
    path = fake_file("p.m3u8", "/Music/a.mp3");
    added[0] = "/Music/b.mp3";
    CHECK_INT(pl_append(path, 1, added_at, &dup), 1);
    CHECK_STR(fake_read("p.m3u8"), "/Music/a.mp3\n/Music/b.mp3\n");

    CASE("append: an empty playlist takes them all");
    path = fake_file("p.m3u8", "");
    added[0] = "/Music/a.mp3";
    added[1] = "/Music/b.mp3";
    CHECK_INT(pl_append(path, 2, added_at, &dup), 2);
    CHECK_STR(fake_read("p.m3u8"), "/Music/a.mp3\n/Music/b.mp3\n");

    CASE("append: comments are not tracks to match against");
    path = fake_file("p.m3u8", "#EXTM3U\n#EXTINF:1,A\n/Music/a.mp3\n");
    added[0] = "/Music/a.mp3";
    CHECK_INT(pl_append(path, 1, added_at, &dup), 0);
    CHECK_INT(dup, 1);

    CASE("append: a relative line matches the same track");
    path = fake_file("p.m3u8", "");
    /* the playlist sits in the test's folder, so a bare name there is
       the same file as that folder's absolute path */
    char same[MAX_PATH];
    snprintf(same, sizeof(same), "%s/a.mp3", fake_dir());
    path = fake_file("p.m3u8", "a.mp3\n");
    added[0] = same;
    CHECK_INT(pl_append(path, 1, added_at, &dup), 0);
    CHECK_INT(dup, 1);

    /* the pass that finds duplicates reads the file once, before any of
       the batch is written: two of the same track in one batch both go
       in. Adding an album, an artist or a genre cannot produce that --
       the database lists a track once. A playlist poured into another
       can, when it holds a track twice: it was written so, and is
       poured so. Written down here so a change is a decision and not a
       surprise. */
    CASE("append: the same track twice in one batch goes in twice");
    path = fake_file("p.m3u8", "");
    added[0] = "/Music/a.mp3";
    added[1] = "/Music/a.mp3";
    CHECK_INT(pl_append(path, 2, added_at, &dup), 2);
    CHECK_INT(dup, 0);
    CHECK_STR(fake_read("p.m3u8"), "/Music/a.mp3\n/Music/a.mp3\n");

    CASE("append: a playlist that is not there is said, not made");
    char gone[MAX_PATH];
    snprintf(gone, sizeof(gone), "%s/gone.m3u8", fake_dir());
    added[0] = "/Music/a.mp3";
    CHECK_INT(pl_append(gone, 1, added_at, &dup), -1);
    CHECK(fake_read("gone.m3u8") == NULL);

    /* whether the file ends on a break is read off its last byte: not
       knowing, a break was taken for granted, and the first track
       added went on the end of the last line */
    CASE("append: the last byte not read, nothing is added");
    path = fake_file("p.m3u8", "/Music/a.mp3");
    added[0] = "/Music/b.mp3";
    fake_reads = 0;
    CHECK_INT(pl_append(path, 1, added_at, &dup), 1);
    int reads = fake_reads;     /* the last of them is that byte's */
    path = fake_file("p.m3u8", "/Music/a.mp3");
    fake_read_stops = reads;
    CHECK_INT(pl_append(path, 1, added_at, &dup), -1);
    CHECK_STR(fake_read("p.m3u8"), "/Music/a.mp3");
    fake_read_stops = 0;
}

/* ---------- Up next saved as a playlist ---------- */

static void t_save(void)
{
    static const struct fake_track q[] = {
        { "/Music/a.mp3", true }, { "/Music/b.mp3", true },
    };
    fake_dir();
    strlcpy((char *)global_settings.playlist_catalog_dir, fake_dir(),
            sizeof(global_settings.playlist_catalog_dir));

    CASE("save: Up next, a line a track, and said");
    fake_queue = q;
    fake_queue_n = 2;
    CHECK(q_save_done("Trip"));
    CHECK_STR(fake_read("Trip.m3u8"), "/Music/a.mp3\n/Music/b.mp3\n");
    CHECK_STR(fake_toast.title, "Playlist saved");

    CASE("save: the file not closed, it is not said saved, nor left half");
    fake_queue = q;
    fake_queue_n = 2;
    fake_close_fails = true;
    CHECK(!q_save_done("Trip 2"));
    fake_close_fails = false;
    CHECK(fake_read("Trip 2.m3u8") == NULL);
    CHECK_INT(fake_toast.kind, TK_ERROR);
}

/* ---------- a list's titles, come after its rows ---------- */

#define LATE 40
static char late_mem[32 * 1024];
static char late_path[LATE][32], late_title[LATE][16];
static struct fake_entry late_db[LATE];
static struct item late_rows[LATE];

static void t_late(void)
{
    static struct arena ar;
    struct column c;
    ar = (struct arena){ .base = late_mem, .size = sizeof(late_mem) };
    memset(&c, 0, sizeof(c));
    memset(late_rows, 0, sizeof(late_rows));
    for (int i = 0; i < LATE; i++)
    {
        snprintf(late_path[i], sizeof(late_path[i]), "/Music/%02d file.mp3", i);
        snprintf(late_title[i], sizeof(late_title[i]), "Title %d", i);
        late_db[i] = (struct fake_entry){ late_path[i], late_title[i], "Band" };
        /* drawn already, under its file's name, and cut to fit */
        late_rows[i] = (struct item){ .file = late_path[i], .name = late_path[i],
                                      .idx = i, .fit_w = 77, .sfit_w = 77 };
    }
    c.kind = K_PLTRACKS;
    c.ar = &ar;
    c.items = late_rows;
    c.count = LATE;

    CASE("late: a row named again is not cut where its old name was");
    fake_db = late_db;
    fake_db_n = LATE;
    fake_db_ram = true;
    pl_name_late(&c);
    CHECK_STR(late_rows[0].name, "Title 0");
    CHECK_INT(late_rows[0].fit_w, 0);
    CHECK_INT(late_rows[0].sfit_w, 0);

    /* the copy in RAM, a commit under way: nothing says the database is
       out, and the search is refused for as long as the commit lasts */
    CASE("late: the search refused for a commit, the rest is named after it");
    fake_db = late_db;
    fake_db_n = LATE;
    fake_db_ram = fake_db_commit = true;
    for (int i = 0; i < 5; i++)
        plf_step(1000000);
    CHECK_STR(late_rows[LATE - 1].name, "file");
    fake_db_commit = false;
    for (int i = 0; i < 5 && plf.on; i++)
        plf_step(1000000);
    CHECK(!plf.on);
    CHECK_STR(late_rows[LATE - 1].name, "Title 39");
    plf_stop();
}

/* ---------- what the user is told ---------- */

static void t_told(void)
{
    CASE("told: one track in");
    added_toast(1, 0, "Road trip");
    CHECK_INT(fake_toast.n, 1);
    CHECK_STR(fake_toast.title, "Added 1 track");
    CHECK_STR(fake_toast.sub, "Road trip");

    CASE("told: several");
    added_toast(3, 0, "Road trip");
    CHECK_STR(fake_toast.title, "Added 3 tracks");

    CASE("told: some were there already");
    added_toast(2, 1, "Road trip");
    CHECK_STR(fake_toast.title, "Added 2 tracks");
    CHECK(strstr(fake_toast.sub, "1") != NULL);

    CASE("told: all of them were");
    added_toast(0, 4, "Road trip");
    CHECK_STR(fake_toast.title, "Already in playlist");

    CASE("told: it could not be written");
    added_toast(-1, 0, "Road trip");
    CHECK_STR(fake_toast.title, "Couldn't add to it");
    CHECK_INT(fake_toast.kind, TK_ERROR);
}

/* ---------- what reading one costs ---------- */
/* On the device every read is a drive command, 1.6 ms of whatever press
   asked for it: read 512 bytes at a time, a playlist cost one command a
   sector -- 412 ms to open a file of a couple thousand tracks, measured.
   Whole sectors go straight into the buffer given, so the size of the
   reads is the whole of the fix, and it is pinned here. */
static void t_reads(void)
{
    static char big[256 * 1024];
    int at = 0;
    for (int i = 0; i < 2000; i++)
        at += sprintf(big + at, "/Music/Some Artist/Some Album/%02d a track.mp3\n", i % 100);
    const char *path = fake_file("big.m3u8", big);
    int most = 4 + at / 8192;       /* half the block, to leave it room */

    CASE("counting a long playlist's tracks reads it in blocks, not in sectors");
    int32_t size = 0;
    int fd = open(path, O_RDONLY);
    CHECK(fd >= 0);
    fake_reads = 0;
    int n = pl_scan(fd, &size);
    int reads = fake_reads;
    close(fd);
    CHECK_INT(n, 2000);
    CHECK_INT(size, at);
    CHECK(reads <= most);

    CASE("reading it line by line costs as few");
    int dup = -1;
    fake_reads = 0;
    CHECK_INT(pl_append(path, 0, added_at, &dup), 0);
    CHECK_INT(dup, 0);
    CHECK(fake_reads <= most + 1);      /* the last byte, for its break */
    int end = open(path, O_RDONLY);     /* nothing added, nothing appended */
    CHECK_INT((int)lseek(end, 0, SEEK_END), at);
    close(end);

    /* a track taken out or moved leaves the file in a few long runs:
       copied track by track, 3 017 of them held a press for a second */
    CASE("writing it again with a track out costs as few, twice over");
    static struct item rows[2000];
    struct column c;
    memset(&c, 0, sizeof(c));
    memset(rows, 0, sizeof(rows));
    for (int i = 0; i < 2000; i++)
        rows[i].idx = i;
    c.items = rows;
    c.count = 2000;
    strlcpy(pl_file, path, sizeof(pl_file));
    int line = at / 2000;
    fake_reads = 0;
    CHECK(pl_rewrite(&c, 1000));
    CHECK(fake_reads <= 2 * most + 4);
    end = open(path, O_RDONLY);
    CHECK_INT((int)lseek(end, 0, SEEK_END), at - line);
    close(end);

    CASE("and with a track moved");
    rows[0].idx = 1500;
    for (int i = 1; i < 1999; i++)
        rows[i].idx = i - 1 + (i > 1500);
    c.count = 1999;
    fake_reads = 0;
    CHECK(pl_rewrite(&c, -1));
    CHECK(fake_reads <= 2 * most + 6);
    const char *now = fake_read("big.m3u8");
    CHECK(now && !strncmp(now, big + 1501 * line, line));
    CHECK(now && !strncmp(now + line, big, line));
}

/* ---------- the list of playlists: a count under every name ---------- */
/* The count is known only at the end of a file; it is kept with the
   size and the date the file had, so that listing reads no further than
   the second track. What must hold: the count shown is the file's, each
   time, whatever was kept. */

static char cat_mem[48 * 1024];
static struct arena cat_ar;
static struct column cat;

/* the catalog listed; the row called name, NULL without one */
static const struct item *listed(const char *name)
{
    cat_ar = (struct arena){ .base = cat_mem, .size = sizeof(cat_mem) };
    memset(&cat, 0, sizeof(cat));
    cat.ar = &cat_ar;
    pl_rows(&cat);
    for (int i = 0; i < cat.count; i++)
        if (!strcmp(cat.items[i].name, name))
            return &cat.items[i];
    return NULL;
}

static const char *count_of(const char *name)
{
    const struct item *it = listed(name);
    return it ? it->sub : NULL;
}

static void t_catalog(void)
{
    strlcpy((char *)global_settings.playlist_catalog_dir, fake_dir(),
            sizeof(global_settings.playlist_catalog_dir));

    CASE("catalog: each playlist says how many tracks it holds");
    fake_file("one.m3u8", "/a.mp3\n");
    fake_file("two.m3u", "#EXTM3U\n/a.mp3\n#EXTINF:2,B\n/b.mp3\n");
    fake_file("none.m3u8", "");
    fake_file("notes.txt", "/a.mp3\n");
    CHECK_STR(count_of("one"), "1 track");
    CHECK_STR(count_of("two"), "2 tracks");
    CHECK_STR(count_of("none"), "0 tracks");
    CHECK(listed("notes") == NULL);
    CHECK_INT(cat.count, 3);

    CASE("catalog: listed again, a long playlist is not read to its end");
    static char big[128 * 1024];
    int at = 0;
    for (int i = 0; i < 2000; i++)
        at += sprintf(big + at, "/Music/Some Artist/Some Album/%02d.mp3\n", i % 100);
    fake_dir();
    fake_file("long.m3u8", big);
    CHECK_STR(count_of("long"), "2000 tracks");
    fake_reads = 0;
    const struct item *row = listed("long");
    CHECK(fake_reads <= 2);
    CHECK_STR(row->sub, "2000 tracks");
    CHECK_STR(row->file, "/Music/Some Artist/Some Album/00.mp3");
    CHECK_STR(row->file2, "/Music/Some Artist/Some Album/01.mp3");

    CASE("catalog: a track added, the count follows");
    fake_dir();
    fake_file("grows.m3u8", "/a.mp3\n/b.mp3\n");
    CHECK_STR(count_of("grows"), "2 tracks");
    fake_file("grows.m3u8", "/a.mp3\n/b.mp3\n/c.mp3\n");
    CHECK_STR(count_of("grows"), "3 tracks");

    CASE("catalog: the same size at another date is another file");
    fake_dir();
    fake_file("same.m3u8", "/a.mp3\n/b.mp3\n");
    fake_dated("same.m3u8", 1700000000);
    CHECK_STR(count_of("same"), "2 tracks");
    fake_file("same.m3u8", "/abcdefgh.mp3\n");
    fake_dated("same.m3u8", 1700000100);
    CHECK_STR(count_of("same"), "1 track");

    CASE("catalog: another playlist of that size and date is not taken for it");
    fake_dir();
    fake_file("gone.m3u8", "/a.mp3\n/b.mp3\n");
    fake_dated("gone.m3u8", 1700000000);
    CHECK_STR(count_of("gone"), "2 tracks");
    remove(fake_file("gone.m3u8", ""));
    fake_file("came.m3u8", "/abcdefgh.mp3\n");
    fake_dated("came.m3u8", 1700000000);
    CHECK_STR(count_of("came"), "1 track");
    CHECK_INT(cat.count, 1);
}

static void run(void)
{
    fake_dir();
    t_catalog();
    t_resolve();
    t_scan();
    t_copy();
    t_rewrite();
    t_pretty();
    t_names();
    t_append();
    t_save();
    t_late();
    t_told();
    t_reads();
}

int main(void)
{
    return fake_main("playlists", run);
}
