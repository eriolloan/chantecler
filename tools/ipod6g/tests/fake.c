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
   table, filled with the host's own calls, and the shell symbols the
   file names but the test does not exercise.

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
void *host_opendir(const char *path);
int host_closedir(void *d);
const char *host_readdir(void *d);
int host_wipe(const char *path);

static size_t f_strlcpy(char *dst, const char *src, size_t n);

/* These are written under their plain names on purpose: a simulator
   build renames them to sim_*, which is the name the shell's files were
   compiled against. Defining them here answers that name. */

int open(const char *path, int flag, ...)
{
    va_list ap;
    va_start(ap, flag);
    int mode = (flag & O_CREAT) ? va_arg(ap, int) : 0666;
    va_end(ap);
    return host_open(path, flag, mode);
}

int close(int fd) { return host_close(fd); }

/* how many reads the code under test asked for: on the device each one
   that crosses a sector is a drive command, 1.6 ms of a button press */
int fake_reads;
ssize_t read(int fd, void *buf, size_t n)
{
    fake_reads++;
    return host_read(fd, buf, n);
}
ssize_t write(int fd, const void *buf, size_t n) { return host_write(fd, buf, n); }
off_t lseek(int fd, off_t off, int whence) { return host_lseek(fd, off, whence); }
int remove(const char *path) { return host_remove(path); }
int rename(const char *from, const char *to) { return host_rename(from, to); }
int mkdir(const char *path) { return host_mkdir(path); }
bool file_exists(const char *path) { return host_exists(path); }

DIR *opendir(const char *path) { return (DIR *)host_opendir(path); }
int closedir(DIR *d) { return host_closedir(d); }

struct dirent *readdir(DIR *d)
{
    static struct dirent e;
    const char *name = host_readdir(d);
    if (!name)
        return NULL;
    f_strlcpy(e.d_name, name, sizeof(e.d_name));
    return &e;
}

static size_t f_strlcpy(char *dst, const char *src, size_t n)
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

static size_t f_strlcat(char *dst, const char *src, size_t n)
{
    size_t d = strnlen(dst, n);
    if (d == n)
        return n + strlen(src);
    return d + f_strlcpy(dst + d, src, n - d);
}

static int f_fdprintf(int fd, const char *fmt, ...)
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

static int f_vsnprintf(char *buf, size_t n, const char *fmt, va_list ap)
{
    return vsnprintf(buf, n, fmt, ap);
}

static int f_snprintf(char *buf, size_t n, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    int r = vsnprintf(buf, n, fmt, ap);
    va_end(ap);
    return r;
}

/* ---------- the database: the files a test says it knows ---------- */
/* None unless said: a search finds nothing, which is what a playlist
   whose tracks are not tagged looks like. */
const struct fake_entry *fake_db;
int fake_db_n;
bool fake_db_ram, fake_db_commit;
int fake_db_passes, fake_db_disk_finds;

/* a search over every path: position is the entry it stands before */
static bool f_tagcache_search(struct tagcache_search *tcs, int tag)
{
    memset(tcs, 0, sizeof(*tcs));
    tcs->valid = true;
    tcs->idx_id = -1;
    if (tag == tag_filename)
        fake_db_passes++;
    return true;
}

static bool f_tagcache_get_next(struct tagcache_search *tcs, char *buf, long n)
{
    if (tcs->position >= fake_db_n)
        return false;
    f_strlcpy(buf, fake_db[tcs->position].path, n);
    tcs->idx_id = tcs->position++;
    return true;
}

static void f_tagcache_search_finish(struct tagcache_search *tcs)
{
    tcs->valid = false;
}

static bool f_tagcache_is_in_ram(void) { return fake_db_ram; }

/* a path as the database wrote it, and no other way */
static bool f_tagcache_find_index(struct tagcache_search *tcs, const char *file)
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

static struct tagcache_stat *f_tagcache_get_stat(void)
{
    static struct tagcache_stat st;
    st.initialized = st.ready = true;
    st.ramcache = fake_db_ram;
    st.commit_step = fake_db_commit;
    return &st;
}

/* ---------- the queue: the tracks a test says play ---------- */
const struct fake_track *fake_queue;
int fake_queue_n;
bool fake_drive_up;
volatile long fake_tick;
int fake_read_ticks;
int fake_file_reads, fake_drive_asks;

static int f_playlist_amount(void) { return fake_queue_n; }

static int f_playlist_get_first_index(const struct playlist_info *p)
{
    (void)p;
    return 0;
}

static int f_playlist_get_display_index(void) { return 1; }

/* a name the core does not hold in RAM is a read of the playlist's file:
   counted, and it takes the time the test says */
static int f_playlist_get_track_info(struct playlist_info *p, int i,
                                     struct playlist_track_info *info)
{
    (void)p;
    if (i < 0 || i >= fake_queue_n)
        return -1;
    if (!fake_queue[i].cached)
    {
        fake_file_reads++;
        fake_tick += fake_read_ticks;
    }
    f_strlcpy(info->filename, fake_queue[i].path, sizeof(info->filename));
    info->index = i;
    info->display_index = i + 1;
    info->attr = 0;
    return 0;
}

/* the core's own, called by its name */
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
    fake_queue_n = fake_db_n = 0;
    fake_db_ram = fake_db_commit = false;
    fake_drive_up = true;
    fake_tick = 1000;
    fake_read_ticks = 0;
    fake_file_reads = fake_drive_asks = fake_db_passes = fake_db_disk_finds = 0;
}

static struct user_settings fake_settings;

static const struct plugin_api fake_api = {
    .open = open,
    .close = close,
    .read = read,
    .write = write,
    .lseek = lseek,
    .remove = remove,
    .rename = rename,
    .mkdir = mkdir,
    .file_exists = file_exists,
    .fdprintf = f_fdprintf,
    .opendir = opendir,
    .closedir = closedir,
    .readdir = readdir,
    .snprintf = f_snprintf,
    .vsnprintf = f_vsnprintf,
    .strlcpy = f_strlcpy,
    .strlcat = f_strlcat,
    .strlen = strlen,
    .strcmp = strcmp,
    .strncmp = strncmp,
    .strcasecmp = strcasecmp,
    .strncasecmp = strncasecmp,
    .strchr = strchr,
    .strrchr = strrchr,
    .memcmp = memcmp,
    .memcpy = memcpy,
    .memchr = memchr,
    .memmove = memmove,
    .memset = memset,
    .qsort = qsort,
    .global_settings = &fake_settings,
    .current_tick = &fake_tick,
    .tagcache_search = f_tagcache_search,
    .tagcache_get_next = f_tagcache_get_next,
    .tagcache_search_finish = f_tagcache_search_finish,
    .tagcache_is_in_ram = f_tagcache_is_in_ram,
    .tagcache_find_index = f_tagcache_find_index,
    .tagcache_get_stat = f_tagcache_get_stat,
    .playlist_amount = f_playlist_amount,
    .playlist_get_first_index = f_playlist_get_first_index,
    .playlist_get_display_index = f_playlist_get_display_index,
    .playlist_get_track_info = f_playlist_get_track_info,
};

const struct plugin_api *rb = &fake_api;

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
int n_playlists;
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
    f_strlcpy(fake_toast.title, title ? title : "", sizeof(fake_toast.title));
    f_strlcpy(fake_toast.sub, sub ? sub : "", sizeof(fake_toast.sub));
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
bool load_column(struct column *c) { (void)c; return true; }
bool db_blocked(void) { return false; }
void select_row(struct column *c, int k) { (void)c; (void)k; }
void qm_reset(void) {}
void start_level(int d, const char *how) { (void)d; (void)how; }
void reset_column(struct column *c, int d) { (void)c; (void)d; }
void header_for(int d) { (void)d; }
void col_place(struct column *c, int s) { (void)c; (void)s; }
void pl_path(const struct item *it, char *buf, size_t n)
{
    (void)it;
    if (n)
        buf[0] = '\0';
}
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
    f_strlcpy(buf, s, n);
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
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s'", fake_root, fake_root);
    if (system(cmd) != 0)
    {
        printf("  FAIL %s: could not make %s\n", fake_case, fake_root);
        fake_fails++;
    }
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
