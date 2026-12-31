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

/* What a shell file needs under it to run on the computer: the core's
   functions it calls, defined here under their own names and answered
   by the host or by what a test says, and the shell symbols the file
   names but the test does not exercise. A function the file calls and
   nothing here defines fails the link, not the test.

   Files are real files, in a folder the test owns, because the code
   under test seeks, rewrites and renames them -- that is the part a
   bug loses a playlist in, so it is the part not to pretend.
   The queue, the database, the drive and the clock are what a test says
   they are (fake.h): a list of tracks, a list of files known, up or
   down, and a tick that only a read of the playlist's file moves. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/playlists.h"
#include "fake.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>

/* ---------- the host's calls, under the core's names ---------- */

/* hostfs.c's, which carry no renaming */
int host_open(const char *path, int flag, int mode);
int host_close(int fd);
long host_read(int fd, void *buf, unsigned long n);
long host_write(int fd, const void *buf, unsigned long n);
long host_lseek(int fd, long off, int whence);
int host_remove(const char *path);
int host_rename(const char *from, const char *to);
int host_mkdir(const char *path);
int host_exists(const char *path);
int host_dirinfo(void *d, const char *name, long *size, long *mtime);
int host_dated(const char *path, long t);
void *host_opendir(const char *path);
int host_closedir(void *d);
const char *host_readdir(void *d);
int host_wipe(const char *path);

/* The file calls are written under their plain names on purpose: a
   simulator build renames them to sim_*, which is the name the shell's
   files were compiled against. Defining them here answers that name.
   The string and memory calls, snprintf and qsort are the host's. */

/* The device's own paths (/.rockbox/...) land in the test's folder:
   the shell's files name them in their defines, and a test reads what
   they left with fake_read("/.rockbox/..."). Everything else -- the
   fake_dir() paths -- passes as it is. */
const char *fake_tr(const char *path)
{
    static char t[2][512];
    static int flip;
    if (strncmp(path, "/.rockbox/", 10))
        return path;
    char *b = t[flip ^= 1];
    snprintf(b, sizeof(t[0]), "%s%s", fake_dir_quiet(), path);
    return b;
}

int open(const char *path, int flag, ...)
{
    va_list ap;
    va_start(ap, flag);
    int mode = (flag & O_CREAT) ? va_arg(ap, int) : 0666;
    va_end(ap);
    return host_open(fake_tr(path), flag, mode);
}

bool fake_close_fails;
int close(int fd)
{
    int rc = host_close(fd);
    return fake_close_fails ? -1 : rc;
}

/* how many reads the code under test asked for: on the device each one
   that crosses a sector is a drive command, 1.6 ms of a button press */
int fake_reads, fake_read_stops;
ssize_t read(int fd, void *buf, size_t n)
{
    fake_reads++;
    if (fake_read_stops && !--fake_read_stops)
        return -1;
    return host_read(fd, buf, n);
}
ssize_t write(int fd, const void *buf, size_t n) { return host_write(fd, buf, n); }
off_t lseek(int fd, off_t off, int whence) { return host_lseek(fd, off, whence); }
int remove(const char *path) { return host_remove(fake_tr(path)); }
bool fake_rename_stops;
int rename(const char *from, const char *to)
{
    return fake_rename_stops ? -1 : host_rename(fake_tr(from), fake_tr(to));
}
int mkdir(const char *path) { return host_mkdir(path); }
bool file_exists(const char *path) { return host_exists(fake_tr(path)); }

DIR *opendir(const char *path) { return (DIR *)host_opendir(path); }
int closedir(DIR *d) { return host_closedir(d); }

struct dirent *readdir(DIR *d)
{
    static struct dirent e;
    const char *name = host_readdir(d);
    if (!name)
        return NULL;
    strlcpy(e.d_name, name, sizeof(e.d_name));
    return &e;
}

struct dirinfo dir_get_info(DIR *d, struct dirent *e)
{
    long size = 0, mtime = 0;
    host_dirinfo(d, e->d_name, &size, &mtime);
    return (struct dirinfo){ .size = size, .mtime = mtime };
}

size_t strlcpy(char *dst, const char *src, size_t n)
{
    size_t l = strlen(src);
    if (n)
    {
        size_t c = l < n - 1 ? l : n - 1;
        memcpy(dst, src, c);
        dst[c] = '\0';
    }
    return l;
}

size_t strlcat(char *dst, const char *src, size_t n)
{
    size_t d = strnlen(dst, n);
    if (d == n)
        return n + strlen(src);
    return d + strlcpy(dst + d, src, n - d);
}

int fdprintf(int fd, const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (n < 0)
        return n;
    if (n > (int)sizeof(buf))
        n = sizeof(buf);
    return (int)write(fd, buf, n);
}

/* ---------- the database: the files a test says it knows ---------- */
/* None unless said: a search finds nothing, which is what a playlist
   whose tracks are not tagged looks like. */
const struct fake_entry *fake_db;
int fake_db_n;
bool fake_db_ram, fake_db_commit;
int fake_db_passes, fake_db_disk_finds;

/* a search over every path: position is the entry it stands before.
   Refused, as the real one refuses, while a commit holds the database. */
bool tagcache_search(struct tagcache_search *tcs, int tag)
{
    memset(tcs, 0, sizeof(*tcs));
    if (fake_db_commit)
        return false;
    tcs->valid = true;
    tcs->idx_id = -1;
    if (tag == tag_filename)
        fake_db_passes++;
    return true;
}

bool tagcache_get_next(struct tagcache_search *tcs, char *buf, long n)
{
    if (tcs->position >= fake_db_n)
        return false;
    strlcpy(buf, fake_db[tcs->position].path, n);
    tcs->idx_id = tcs->position++;
    return true;
}

void tagcache_search_finish(struct tagcache_search *tcs)
{
    tcs->valid = false;
}

bool tagcache_is_in_ram(void) { return fake_db_ram; }

/* a path as the database wrote it, and no other way */
bool tagcache_find_index(struct tagcache_search *tcs, const char *file)
{
    if (!fake_db_ram)
        fake_db_disk_finds++;
    for (int i = 0; i < fake_db_n; i++)
        if (!strcmp(fake_db[i].path, file))
        {
            memset(tcs, 0, sizeof(*tcs));
            tcs->valid = true;
            tcs->idx_id = i;
            return true;
        }
    return false;
}

int fake_db_queued, fake_db_writes, fake_db_waits, fake_db_wakes;
int fake_db_writeouts;
long fake_db_last[3];

void tagcache_update_numeric(int idx_id, int tag, long data)
{
    if (fake_db_queued >= FAKE_DB_QUEUE)
    {
        fake_db_waits++;        /* the real one sleeps until the flush */
        fake_db_queued = 0;
    }
    fake_db_queued++;
    fake_db_writes++;
    fake_db_last[0] = idx_id;
    fake_db_last[1] = tag;
    fake_db_last[2] = data;
}

bool tagcache_commands_room(int n)
{
    if (FAKE_DB_QUEUE - fake_db_queued >= n)
        return true;
    fake_db_wakes++;
    return false;
}

/* the caller's own flush: refused while a commit holds the index */
bool tagcache_commands_make_room(int n)
{
    if (FAKE_DB_QUEUE - fake_db_queued < n && !fake_db_commit)
        fake_db_queued = 0;
    return FAKE_DB_QUEUE - fake_db_queued >= n;
}

void tagcache_commands_write(void)
{
    fake_db_writeouts++;
}

void tagcache_mark_played(int idx_id, bool played)
{
    tagcache_update_numeric(idx_id, tag_playcount, played);
}

struct tagcache_stat *tagcache_get_stat(void)
{
    static struct tagcache_stat st;
    st.initialized = st.ready = true;
    st.ramcache = fake_db_ram;
    st.commit_step = fake_db_commit;
    return &st;
}

/* ---------- the queue: the tracks a test says play ---------- */
const struct fake_track *fake_queue;
int fake_queue_n, fake_queue_at;
bool fake_drive_up;
volatile long current_tick;     /* the core's clock, the test's to set */
int fake_read_ticks;
int fake_file_reads, fake_drive_asks;

int playlist_amount(void) { return fake_queue_n; }

int playlist_get_first_index(const struct playlist_info *p)
{
    (void)p;
    return 0;
}

int playlist_get_display_index(void) { return fake_queue_at + 1; }

/* a name the core does not hold in RAM is a read of the playlist's file:
   counted, and it takes the time the test says */
int playlist_get_track_info(struct playlist_info *p, int i,
                            struct playlist_track_info *info)
{
    (void)p;
    if (i < 0 || i >= fake_queue_n)
        return -1;
    if (!fake_queue[i].cached)
    {
        fake_file_reads++;
        current_tick += fake_read_ticks;
    }
    strlcpy(info->filename, fake_queue[i].path, sizeof(info->filename));
    info->index = i;
    info->display_index = i + 1;
    info->attr = 0;
    return 0;
}

bool playlist_track_cached(struct playlist_info *p, int i)
{
    (void)p;
    return i >= 0 && i < fake_queue_n && fake_queue[i].cached;
}

/* the drive, as the loop asks for it before a read (art.h) */
bool disk_up(void)
{
    if (!fake_drive_up)
        fake_drive_asks++;
    return fake_drive_up;
}

void fake_world_reset(void)
{
    fake_queue = NULL;
    fake_db = NULL;
    fake_queue_n = fake_db_n = fake_queue_at = 0;
    fake_db_ram = fake_db_commit = false;
    fake_drive_up = true;
    current_tick = 1000;
    fake_read_ticks = 0;
    fake_rename_stops = fake_close_fails = false;
    fake_read_stops = 0;
    fake_file_reads = fake_drive_asks = fake_db_passes = fake_db_disk_finds = 0;
    fake_db_queued = fake_db_writes = fake_db_waits = fake_db_wakes = 0;
    fake_db_writeouts = 0;
}

struct user_settings global_settings;

/* the core's, named by the file under test and not exercised by it */
void playlist_start(int start_index, unsigned long elapsed, unsigned long offset)
{
    (void)start_index; (void)elapsed; (void)offset;
}

/* ---------- the shell around the file under test ---------- */

/* An arena a test gave a base is the real thing, items from its start
   and strings from its end (shell.c's two functions, as they are): the
   code under test reads what is left of it. One without is just a
   block: the tests are short-lived. */
static char arena_mem[64 * 1024];
static size_t arena_at;

struct arena arenas[MAX_LEVELS];
struct column cols[MAX_LEVELS];
int depth;
struct liftrow lift;
bool cap_held;
char tcs_buf[1024], fn_buf[MAX_PATH], sub_buf[1024];

const char *arena_str(struct arena *a, const char *s)
{
    size_t n = strlen(s) + 1;
    if (a && a->base)
    {
        if (a->items_used + a->str_used + n > a->size)
            return NULL;
        a->str_used += n;
        return memcpy(a->base + a->size - a->str_used, s, n);
    }
    if (arena_at + n > sizeof(arena_mem))
        return NULL;
    char *p = arena_mem + arena_at;
    memcpy(p, s, n);
    arena_at += n;
    return p;
}

void *arena_items(struct arena *a, size_t n)
{
    size_t sz = n * sizeof(struct item);
    if (a && a->base)
    {
        if (a->items_used + sz + a->str_used > a->size)
            return NULL;
        void *p = a->base + a->items_used;
        a->items_used += sz;
        return p;
    }
    arena_at = (arena_at + 7) & ~(size_t)7;
    if (arena_at + sz > sizeof(arena_mem))
        return NULL;
    void *p = arena_mem + arena_at;
    arena_at += sz;
    memset(p, 0, sz);
    return p;
}

void fake_arena_reset(void) { arena_at = 0; }

/* what the tests watch rather than draw */
struct fake_toast fake_toast;

void toast_show(int kind, int icon, const char *title, const char *sub)
{
    fake_toast.n++;
    fake_toast.kind = kind;
    fake_toast.icon = icon;
    strlcpy(fake_toast.title, title ? title : "", sizeof(fake_toast.title));
    strlcpy(fake_toast.sub, sub ? sub : "", sizeof(fake_toast.sub));
}

void fake_toast_reset(void) { memset(&fake_toast, 0, sizeof(fake_toast)); }

/* the database's root, as db_rel() trims it off a path */
const char *db_rel(const char *path)
{
    const char *root = "/Music/";
    size_t n = strlen(root);
    return strncmp(path, root, n) ? path : path + n - 1;
}

/* the screen, the levels and the loaders: named by the file under test,
   not exercised by it */
void toast_hide(void) {}
/* queue.c's own when the test links that file: this one gives way */
__attribute__((weak)) void qm_reset(void) {}
bool load_column(struct column *c) { (void)c; return true; }
bool db_blocked(void) { return false; }
void select_row(struct column *c, int k) { (void)c; (void)k; }
void start_level(int d, const char *how) { (void)d; (void)how; }
void reset_column(struct column *c, int d) { (void)c; (void)d; }
void header_for(int d) { (void)d; }
void col_place(struct column *c, int s) { (void)c; (void)s; }
void scene_capture(void) {}
void tick(void) {}
void kb_open(const char *title, const char *text, bool presel,
             bool (*done)(const char *s))
{
    (void)title; (void)text; (void)presel; (void)done;
}

/* the title and the artist of the entry a search stands on */
bool entry_tag(struct tagcache_search *tcs, int tag, char *buf, long n)
{
    if (tcs->idx_id < 0 || tcs->idx_id >= fake_db_n)
        return false;
    const struct fake_entry *e = &fake_db[tcs->idx_id];
    const char *s = tag == tag_title ? e->title : tag == tag_artist ? e->artist : NULL;
    if (!s)
        return false;
    strlcpy(buf, s, n);
    return true;
}
void cat_filters(const struct column *c, int k, struct column *n)
{
    (void)c; (void)k; (void)n;
}
uint32_t album_key(const char *album, const char *artist)
{
    (void)album; (void)artist;
    return 0;
}
uint32_t name_key(const char *s) { (void)s; return 0; }
uint32_t dir_key(const char *path) { (void)path; return 0; }
bool is_episode(const char *path) { (void)path; return false; }
uint32_t ep_show(struct tagcache_search *tcs, const char *path, char *buf, size_t n)
{
    (void)tcs; (void)path;
    if (n)
        buf[0] = '\0';
    return 0;
}

/* ---------- files a test owns ---------- */

int fake_fails, fake_cases;
const char *fake_case = "?";

static char fake_root[256];

const char *fake_dir(void)
{
    if (!fake_root[0])
    {
        const char *tmp = getenv("TMPDIR");
        snprintf(fake_root, sizeof(fake_root), "%s/rbtests/files",
                 tmp && tmp[0] ? tmp : "/tmp");
    }
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s/.rockbox'",
             fake_root, fake_root);
    if (system(cmd) != 0)
    {
        printf("  FAIL %s: could not make %s\n", fake_case, fake_root);
        fake_fails++;
    }
    return fake_root;
}

/* the folder as it stands, for fake_tr: nothing wiped */
const char *fake_dir_quiet(void)
{
    if (!fake_root[0])
        fake_dir();
    return fake_root;
}

/* a ring, so two paths held at once stay two paths */
static char fake_paths[4][512];
static int fake_path_at;

const char *fake_file(const char *name, const char *text)
{
    char *fake_path = fake_paths[fake_path_at++ % 4];
    snprintf(fake_path, 512, "%s/%s", fake_root, name);
    FILE *f = fopen(fake_path, "wb");
    if (!f)
    {
        printf("  FAIL %s: could not write %s\n", fake_case, fake_path);
        fake_fails++;
        return fake_path;
    }
    fwrite(text, 1, strlen(text), f);
    fclose(f);
    return fake_path;
}

void fake_dated(const char *name, long t)
{
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", fake_root, name);
    host_dated(path, t);
}

const char *fake_read(const char *name)
{
    static char buf[64 * 1024];
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", fake_root, name);
    FILE *f = fopen(path, "rb");
    if (!f)
        return NULL;
    size_t n = fread(buf, 1, sizeof(buf) - 1, f);
    fclose(f);
    buf[n] = '\0';
    return buf;
}

int fake_main(const char *what, void (*run)(void))
{
    printf("%s\n", what);
    run();
    if (fake_fails)
        printf("  %d of %d cases failed\n", fake_fails, fake_cases);
    else
        printf("  %d cases ok\n", fake_cases);
    return fake_fails ? 1 : 0;
}
