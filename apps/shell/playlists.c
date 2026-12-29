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

/* The playlists: the core's catalog of .m3u files, their rows (the
   first two tracks' covers, in the order the file lists them), the
   tracks of one, and making them -- new, renamed, appended to,
   reordered, deleted.

   A playlist is a file of paths, which the database may or may not
   know: a row's cover comes from a pass over the database matching
   those paths, hashed, never a lookup per line. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/loaders.h"
#include "shell/art.h"
#include "shell/layout.h"
#include "shell/widgets.h"
#include "shell/playlists.h"
#include "shell/queue.h"
#include "shell/keyboard.h"

/* ---------- playlists ---------- */
/* the .m3u/.m3u8 files of the core's playlist catalog. A playlist's rows
   are its lines as the core counts them, so that row n plays track n of
   the file the core loads; the database names those it has. */
#define PT_ADD      (-1)    /* an empty playlist's only row's sort: Add Tracks */
#define PL_TRACKS 8192      /* the most listed; the file plays whole */
#define PL_NEW      (-1)    /* the playlists' first row's sort: New Playlist */
char pl_file[MAX_PATH];      /* the playlist whose tracks are listed */

const char *pl_dir(void)
{
    const char *d = global_settings.playlist_catalog_dir;
    return d[0] ? d : "/Playlists";
}

/* their order, once one was moved: their files' names, one a line. Those
   not in it come after those in it, by name. */
#define PL_ORDER    ROCKBOX_DIR "/playlist_order.txt"
#define PL_UNLISTED 0x7fffffff

static bool is_playlist(const char *name)
{
    const char *ext = strrchr(name, '.');
    return ext && (!strcasecmp(ext, ".m3u") || !strcasecmp(ext, ".m3u8"));
}

/* Every read of a playlist goes through this one buffer, and its size is
   a bill the drive sends: a read of 512 bytes is one drive command, 1.6
   ms on the device, so a file of a couple thousand tracks took hundreds
   of them -- 412 ms held in the press that opened it, measured. Whole
   sectors go straight into the buffer given (firmware/common/file.c), so
   one command now carries thirty-two of them.

   The interface's thread is its only user, as it is of the loaders'
   scratch: no two of these read at once -- pl_rows closes its last file
   before pl_order starts, pl_scan ends before pl_copy starts. */
#define PL_BUF  (16 * 1024)
static char pl_buf[PL_BUF] STORAGE_ALIGN_ATTR;

/* a playlist's lines as the core indexes them: '\n' and '\r' both end
   one, empty ones are none, the UTF-8 BOM is skipped. Long lines are cut. */

void pl_open(struct plreader *r, int fd)
{
    *r = (struct plreader){ .fd = fd, .first = true };
}

bool pl_line(struct plreader *r, char *line, int size)
{
    int len = 0;
    while (1)
    {
        if (r->at >= r->n)
        {
            r->n = read(r->fd, pl_buf, PL_BUF);
            r->at = 0;
            r->no_nl = false;
            if (r->n <= 0)
                break;
        }
        const char *from = pl_buf + r->at;
        int left = r->n - r->at, i = 0;
        if (!len)       /* the breaks before a line are none of it */
        {
            while (i < left && (from[i] == '\n' || from[i] == '\r'))
                i++;
            r->at += i;
            from += i;
            left -= i;
            if (!left)
                continue;
        }
        /* where the line ends: memchr walks words where a loop walked
           bytes. A block without a '\n' is searched for one once, not
           once a line, or a file written with '\r' alone would be read
           in squares. */
        const char *nl = r->no_nl ? NULL : memchr(from, '\n', left);
        if (!nl)
            r->no_nl = true;
        int seg = nl ? (int)(nl - from) : left;
        const char *cr = memchr(from, '\r', seg);
        i = cr ? (int)(cr - from) : seg;
        int take = MIN(i, size - 1 - len);      /* a long line is cut, not kept */
        if (take > 0)
        {
            memcpy(line + len, from, take);
            len += take;
        }
        r->at += i;
        if (cr || nl)   /* the break is in this block: the line ends here */
        {
            r->at++;
            break;
        }
    }
    line[len] = '\0';
    bool bom = r->first && !strncmp(line, "\xef\xbb\xbf", 3);
    r->first = false;
    if (bom)
    {
        memmove(line, line + 3, len - 2);
        len -= 3;
        if (!len)
            return pl_line(r, line, size);     /* nothing but the BOM */
    }
    return len > 0;
}

/* Is the line already a path from the root, to be taken as it stands?
   One pass asks what the loops of pl_resolve ask between them: a '\\' to
   turn, a blank at the end, an empty, "." or ".." step. Nearly every
   line of nearly every playlist is clean, and three thousand of them
   are a button press, so the passes over each are what counts. */
static bool pl_plain(const char *line)
{
    if (line[0] != '/')
        return false;
    const char *p = line;
    for (; *p; p++)
    {
        if (*p == '\\')
            return false;
        if (*p == '/' && (p[1] == '/' || p[1] == '\0'
                          || (p[1] == '.' && (p[2] == '/' || p[2] == '\0'
                              || (p[2] == '.' && (p[3] == '/' || p[3] == '\0'))))))
            return false;
    }
    return p == line || (p[-1] != ' ' && p[-1] != '\t');
}

/* the line resolved and put in the arena, with one copy where the line
   is already a path from the root -- which is nearly every line */
static const char *pl_keep(struct arena *a, const char *dir, char *line, char *scratch, int size)
{
    if (pl_plain(line))
        return arena_str(a, line);
    pl_resolve(dir, line, scratch, size);
    return arena_str(a, scratch);
}

/* a line as a path from the root, the way the core reads it: '\' made
   '/', trailing blanks and a drive dropped, relative to the playlist's
   folder; "." and ".." folded */
void pl_resolve(const char *dir, char *line, char *out, int size)
{
    char tmp[MAX_PATH];
    int n = strlen(line);
    while (n && (line[n - 1] == ' ' || line[n - 1] == '\t'))
        line[--n] = '\0';
    /* One pass asks the two questions the loops below ask between them:
       is there a '\' to turn, and is this already a path from the root
       with no empty, "." or ".." step in it? Nearly every line of nearly
       every playlist is, and then the whole of the work is one copy --
       three thousand lines is a button press, so the passes count. */
    bool plain = line[0] == '/';
    for (char *p = line; *p; p++)
    {
        if (*p == '\\')
        {
            *p = '/';
            plain = false;
        }
        else if (*p == '/' && (p[1] == '/' || p[1] == '\0'
                               || (p[1] == '.' && (p[2] == '/' || p[2] == '\0'
                                   || (p[2] == '.' && (p[3] == '/' || p[3] == '\0'))))))
            plain = false;
    }
    if (plain && n < size)
    {
        memcpy(out, line, n + 1);
        return;
    }
    const char *s = line;
    if (((s[0] | 0x20) >= 'a' && (s[0] | 0x20) <= 'z') && s[1] == ':')
        s += 2;
    if (s[0] == '/')
        strlcpy(tmp, s, sizeof(tmp));
    else
        snprintf(tmp, sizeof(tmp), "%s/%s", dir, s);
    int o = 0;
    for (const char *p = tmp; *p; )
    {
        while (*p == '/')
            p++;
        const char *e = p;
        while (*e && *e != '/')
            e++;
        int l = e - p;
        if (l == 2 && p[0] == '.' && p[1] == '.')
            while (o > 0 && out[--o] != '/')
                ;
        else if (l && !(l == 1 && p[0] == '.') && o + 1 + l < size)
        {
            out[o++] = '/';
            memcpy(out + o, p, l);
            o += l;
        }
        p = e;
    }
    if (!o)
        out[o++] = '/';
    out[o] = '\0';
}

/* a track's cover without its album's name: its folder's, as Now
   Playing keys an untagged one */
uint32_t dir_key(const char *path)
{
    char dir[MAX_PATH];
    strlcpy(dir, path, sizeof(dir));
    char *sl = strrchr(dir, '/');
    if (sl)
        *sl = '\0';
    return name_key(dir) ^ 0x80000000u;
}

/* a path's hash, case folded as FAT names are */
uint32_t path_hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s)
    {
        unsigned char ch = *s++;
        h = (h ^ (ch >= 'A' && ch <= 'Z' ? ch | 0x20 : ch)) * 16777619u;
    }
    return h;
}

struct plhash pl_hs[PL_TRACKS];
static int cmp_plhash(const void *a, const void *b)
{
    const struct plhash *x = a, *y = b;
    return x->h < y->h ? -1 : x->h > y->h;
}

/* What the slowest open of a playlist's tracks cost, for the journal,
   told apart: the file, read and turned into rows, against the database
   pass that names them. The two have nothing in common to cure, hence
   the split. */
static struct plload {
    unsigned long us, file_us, name_us;
    int tracks, bytes;
} plload;

void plload_log(int fd)
{
    if (!plload.us)
        return;
    fdprintf(fd, "playlist opened, slowest %lu.%lu ms: file %lu.%lu (%d tracks, %d KB); "
                 "the rows on screen named %lu.%lu, the rest a slice a frame\n",
                 MS(plload.us), MS(plload.file_us), plload.tracks, plload.bytes >> 10,
                 MS(plload.name_us));
}

/* the database's entry under tcs against the n sorted paths hashed in hs:
   each one it is goes to hit() and out of hs; how many */
static int db_match(struct tagcache_search *tcs, struct plhash *hs, int n,
                    const char *(*path)(int), void (*hit)(struct tagcache_search *, int))
{
    const char *p = db_rel(tcs_buf);
    uint32_t h = path_hash(p);
    int lo = 0, hi = n, got = 0;
    while (lo < hi)
    {
        int mid = (lo + hi) / 2;
        if (hs[mid].h < h)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (int j = lo; j < n && hs[j].h == h; j++)
    {
        int i = hs[j].i;
        if (i < 0 || strcasecmp(db_rel(path(i)), p))
            continue;
        hs[j].i = -1;
        got++;
        hit(tcs, i);
    }
    return got;
}

/* one pass over the database for the n paths hashed in pl_hs: each one
   found goes to hit() with its entry, a path listed twice twice */
struct column *db_col;
void db_pass(int n, const char *(*path)(int), void (*hit)(struct tagcache_search *, int))
{
    qsort(pl_hs, n, sizeof(pl_hs[0]), cmp_plhash);
    struct tagcache_search tcs;
    int left = n;
    if (!left || !tagcache_search(&tcs, tag_filename))
        return;
    while (left && tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
        left -= db_match(&tcs, pl_hs, n, path, hit);
    tagcache_search_finish(&tcs);
}

/* ---------- a playlist's tracks, checked by the row ---------- */
struct psel psel;

bool psel_has(int k)
{
    return k < PL_TRACKS && (psel.bits[k >> 3] >> (k & 7) & 1);
}

void psel_set(int k, bool on)
{
    if (k >= PL_TRACKS || psel_has(k) == on)
        return;
    psel.bits[k >> 3] ^= 1 << (k & 7);
    psel.n += on ? 1 : -1;
    if (on)
        psel.last = k;
}

void psel_start(int k)
{
    memset(&psel, 0, sizeof(psel));
    psel.on = true;
    psel_set(k, true);
}

/* the picker is up: the layout asks, it needs nothing else of it */

/* ---------- a playlist's rows, and its tracks ---------- */
/* the playlists' first two tracks, keyed by album as their rows will be */
static const char *pl_head_path(int i)
{
    const struct item *it = &db_col->items[i >> 1];
    return i & 1 ? it->file2 : it->file;
}

static void pl_head_hit(struct tagcache_search *tcs, int i)
{
    struct item *it = &db_col->items[i >> 1];
    if (entry_tag(tcs, tag_album, sub_buf, sizeof(sub_buf)))
        *(i & 1 ? &it->key2 : &it->key) = album_key(sub_buf,
            entry_tag(tcs, tag_albumartist, fn_buf, sizeof(fn_buf))
            || entry_tag(tcs, tag_artist, fn_buf, sizeof(fn_buf))
                ? fn_buf : NULL);
}

/* the playlist of row it is the file named file */
static bool pl_named(const struct item *it, const char *file)
{
    int n = strlen(it->name);
    return !strncasecmp(file, it->name, n) && file[n] == '.'
           && !strcasecmp(file + n + 1, it->name + n + 1);
}

static int cmp_plorder(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    if (x->sort != y->sort)
        return x->sort < y->sort ? -1 : 1;
    return strcasecmp(x->name, y->name);
}

/* the rows in the order kept, by name without one */
static void pl_order(struct column *c)
{
    struct plreader r;
    for (int i = 0; i < c->count; i++)
        c->items[i].sort = PL_UNLISTED;
    int fd = open(PL_ORDER, O_RDONLY);
    if (fd >= 0)
    {
        pl_open(&r, fd);
        for (int rank = 0; pl_line(&r, tcs_buf, sizeof(tcs_buf)); rank++)
            for (int i = 0; i < c->count; i++)
                if (c->items[i].sort == PL_UNLISTED && pl_named(&c->items[i], tcs_buf))
                {
                    c->items[i].sort = rank;
                    break;
                }
        close(fd);
    }
    qsort(c->items, c->count, sizeof(struct item), cmp_plorder);
    for (int i = 0; i < c->count; i++)
        c->items[i].sort = 0;
}

/* the order kept: list c's, its row k named file instead, or left out */
static void pl_order_write(const struct column *c, int k, const char *file)
{
    int fd = open(PL_ORDER, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    for (int i = 0; i < c->count; i++)
    {
        const struct item *it = &c->items[i];
        if (it->sort == PL_NEW)
            continue;
        if (i != k)
            fdprintf(fd, "%s.%s\n", it->name, it->name + strlen(it->name) + 1);
        else if (file)
            fdprintf(fd, "%s\n", file);
    }
    close(fd);
}

/* a playlist made: last in the order, when there is one */
static void pl_order_add(const char *name, const char *ext)
{
    int fd = open(PL_ORDER, O_WRONLY | O_APPEND);
    if (fd < 0)
        return;
    fdprintf(fd, "%s.%s\n", name, ext);
    close(fd);
}

/* How many tracks a playlist holds is known only at the end of its file,
   and the list of playlists says it under every name: reading them all
   to the end was the longest press left -- 99.5 ms for five files, one
   of 226 KB, measured. So a count is kept with the size and the date
   its file had when it was counted, and a file that still has both is
   read no further than its second track, for the covers. PL_COUNTS
   carries them over a restart and is never more than a saving: lost or
   cut short, the files are counted again.

   The table follows the listing row for row, so that what is past the
   last row afterwards names playlists that are gone. */
#define PL_COUNTS   ROCKBOX_DIR "/playlist_counts.dat"
#define PL_KEPT     64      /* the playlists past these are counted each time */
struct plcount { uint32_t name, size, mtime; int32_t n; };
static struct plcount pl_kept[PL_KEPT];
static int pl_nkept = -1;       /* -1: PL_COUNTS not read yet */

static void pl_counts_load(void)
{
    pl_nkept = 0;
    int fd = open(PL_COUNTS, O_RDONLY);
    if (fd < 0)
        return;
    int n = read(fd, pl_kept, sizeof(pl_kept));
    close(fd);
    if (n > 0)
        pl_nkept = n / sizeof(struct plcount);
}

static void pl_counts_save(void)
{
    int fd = open(PL_COUNTS, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    write(fd, pl_kept, pl_nkept * sizeof(struct plcount));
    close(fd);
}

/* row i's place in the table, holding what was kept under that name, or
   a count of -1 with none; i is at most one past the rows placed */
static struct plcount *pl_kept_at(int i, uint32_t name)
{
    struct plcount was = pl_kept[i];
    int j = i;
    while (j < pl_nkept && pl_kept[j].name != name)
        j++;
    if (j < pl_nkept)
    {
        pl_kept[i] = pl_kept[j];
        pl_kept[j] = was;
    }
    else
    {
        if (i < pl_nkept && pl_nkept < PL_KEPT)
            pl_kept[pl_nkept] = was;    /* its own row may yet come */
        if (pl_nkept < PL_KEPT)
            pl_nkept++;
        pl_kept[i] = (struct plcount){ name, 0, 0, -1 };
    }
    return &pl_kept[i];
}

bool pl_rows(struct column *c);

/* New Playlist, then the catalog's playlists */
bool load_playlists(struct column *c)
{
    bool ok = pl_rows(c);
    struct item *it = arena_items(c->ar, 1);
    if (it)
    {
        memmove(c->items + 1, c->items, c->count * sizeof(struct item));
        memset(c->items, 0, sizeof(struct item));
        c->items[0].name = "New Playlist";
        c->items[0].sort = PL_NEW;
        c->count++;
    }
    return ok || c->count;
}

/* the catalog's playlists, each with its count and the covers of its
   first two tracks. The name is stored "Name\0ext": the file is name +
   '.' + ext. */
bool pl_rows(struct column *c)
{
    struct plreader r;
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    const char *pd = pl_dir();
    DIR *dir = opendir(pd);
    if (!dir)
        return false;
    if (pl_nkept < 0)
        pl_counts_load();
    bool counted = false;
    char buf[32];
    struct dirent *de;
    while ((de = readdir(dir)))
    {
        if (!is_playlist((char *)de->d_name))
            continue;
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        memset(it, 0, sizeof(*it));
        char *name = (char *)arena_str(a, (char *)de->d_name);
        if (!name)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        struct dirinfo info = dir_get_info(dir, de);
        struct plcount *k = c->count < PL_KEPT
                            ? pl_kept_at(c->count, path_hash(name)) : NULL;
        bool known = k && k->n >= 0 && k->size == (uint32_t)info.size
                     && k->mtime == (uint32_t)info.mtime;
        snprintf(fn_buf, sizeof(fn_buf), "%s%s%s", pd,
                     pd[strlen(pd) - 1] == '/' ? "" : "/", name);
        *strrchr(name, '.') = '\0';
        it->name = name;
        int n = 0;
        int fd = open(fn_buf, O_RDONLY);
        if (fd >= 0)
        {
            strlcpy(sub_buf, fn_buf, sizeof(sub_buf));
            *strrchr(sub_buf, '/') = '\0';
            pl_open(&r, fd);
            while (!(known && n == 2) && pl_line(&r, tcs_buf, sizeof(tcs_buf)))
            {
                if (tcs_buf[0] == '#')
                    continue;
                if (n++ < 2)
                {
                    pl_resolve(sub_buf, tcs_buf, fn_buf, sizeof(fn_buf));
                    const char *f = arena_str(a, fn_buf);
                    *(n == 1 ? &it->file : &it->file2) = f;
                    *(n == 1 ? &it->key : &it->key2) = f ? dir_key(f) : 0;
                }
            }
            close(fd);
            if (known)
                n = k->n;
            else if (k)
            {
                *k = (struct plcount){ k->name, info.size, info.mtime, n };
                counted = true;
            }
        }
        snprintf(buf, sizeof(buf), "%d track%s", n, n == 1 ? "" : "s");
        it->sub = arena_str(a, buf);
        c->count++;
    }
    closedir(dir);
    if (counted || pl_nkept != MIN(c->count, PL_KEPT))
    {
        pl_nkept = MIN(c->count, PL_KEPT);
        pl_counts_save();
    }
    pl_order(c);
    int nh = 0;
    for (int i = 0; i < c->count && nh + 2 <= PL_TRACKS; i++)
    {
        const struct item *it = &c->items[i];
        if (it->file)
            pl_hs[nh++] = (struct plhash){ path_hash(db_rel(it->file)), 2 * i };
        if (it->file2)
            pl_hs[nh++] = (struct plhash){ path_hash(db_rel(it->file2)), 2 * i + 1 };
    }
    db_col = c;
    db_pass(nh, pl_head_path, pl_head_hit);
    return c->count > 0;
}

/* a playlist's track named from its entry */
const char *pltrack_path(int i) { return db_col->items[i].file; }

void pltrack_hit(struct tagcache_search *tcs, int i)
{
    struct item *it = &db_col->items[i];
    struct arena *a = db_col->ar;
    it->fit_w = it->sfit_w = 0;     /* drawn under its file's name, maybe */
    if (entry_tag(tcs, tag_title, sub_buf, sizeof(sub_buf)))
        it->name = arena_str(a, sub_buf) ?: it->name;
    if (entry_tag(tcs, tag_artist, sub_buf, sizeof(sub_buf)))
        it->sub = arena_str(a, sub_buf);
    /* an episode stands on its show's cover, keyed as the shows' list
       keys it, when it embeds none of its own (Up next draws them so) */
    if (db_col->kind == K_QUEUE && is_episode(it->file))
        it->key = ep_show(tcs, it->file, sub_buf, sizeof(sub_buf));
    else if (entry_tag(tcs, tag_album, sub_buf, sizeof(sub_buf)))
        it->key = album_key(sub_buf,
            entry_tag(tcs, tag_albumartist, fn_buf, sizeof(fn_buf))
                ? fn_buf : it->sub);
}

/* the database off the disk, its pass takes seconds: the tracks show
   under their files' names at once, and the pass goes on a slice a frame
   (plf_step), naming them as it finds them. Its paths are its own, the
   queue's naming uses pl_hs meanwhile; a track is found by its place in
   the file (idx), the rows moving under it. */
struct plfind plf;
static struct plhash plf_hs[PL_TRACKS];

void plf_stop(void)
{
    if (plf.searching)
        tagcache_search_finish(&plf.tcs);
    plf.on = plf.searching = false;
}

/* the row of the track at place i in the file */
static int plf_row(int i)
{
    const struct item *items = plf.c->items;
    int n = plf.c->count;
    for (int d = 0; d < n; d++)
    {
        if (i + d < n && items[i + d].idx == i)
            return i + d;
        if (d && i - d >= 0 && items[i - d].idx == i)
            return i - d;
    }
    return i;
}

static const char *plf_path(int i) { return plf.c->items[plf_row(i)].file; }

static void plf_hit(struct tagcache_search *tcs, int i)
{
    pltrack_hit(tcs, plf_row(i));
}

/* the pass on for budget_us at most; true when rows were named */
bool plf_step(unsigned long budget_us)
{
    if (!plf.on)
        return false;
    unsigned long t0 = NOW_US();
    if (plf.hashing)
    {
        const struct column *c = plf.c;
        while (plf.hashed < c->count && plf.hashed < PL_TRACKS)
        {
            struct item *it = &c->items[plf.hashed++];
            if (it->file)
            {
                pl_dress(c->ar, it);
                plf_hs[plf.n++] = (struct plhash){ path_hash(db_rel(it->file)), it->idx };
            }
            if (!(plf.hashed & 63) && NOW_US() - t0 >= budget_us)
                return false;
        }
        qsort(plf_hs, plf.n, sizeof(plf_hs[0]), cmp_plhash);
        plf.left = plf.n;
        plf.hashing = false;
        if (!plf.n)
        {
            plf_stop();
            return false;
        }
        return false;       /* the scan starts on the next slice */
    }
    if (!plf.searching && !(plf.searching = tagcache_search(&plf.tcs, tag_filename)))
    {
        /* refused for a commit, which ends: the titles are owed still,
           and with the copy in RAM nothing else will ask for them again
           (db_blocked() is false all along). Refused for good, a
           database that is not there: nothing to wait for. */
        const struct tagcache_stat *st = tagcache_get_stat();
        if (!st || st->commit_step <= 0)
            plf_stop();
        return false;
    }
    int left = plf.left;
    bool end = false;
    db_col = plf.c;
    while (plf.left && !end && NOW_US() - t0 < budget_us)
    {
        if (!(end = !tagcache_get_next(&plf.tcs, tcs_buf, sizeof(tcs_buf))))
            plf.left -= db_match(&plf.tcs, plf_hs, plf.n, plf_path, plf_hit);
    }
    bool named = plf.left != left;
    if (!plf.left || end)
        plf_stop();
    return named;
}

/* the name a track shows before the database names it, and the one it
   keeps when the database does not know it: its file's, without the
   extension, a track number ("03 ", "1-01 ") or underscores */
const char *pl_pretty(struct arena *a, const char *file)
{
    const char *b = strrchr(file, '/');
    b = b ? b + 1 : file;
    char tmp[256];
    strlcpy(tmp, b, sizeof(tmp));
    char *dot = strrchr(tmp, '.');
    if (dot && dot != tmp)
        *dot = '\0';
    char *s = tmp;
    for (int g = 0; g < 2; g++)     /* at most "disc-track": two groups */
    {
        char *p = s;
        while (*p >= '0' && *p <= '9' && p - s < 3)
            p++;
        if (p == s || (*p != ' ' && *p != '-' && *p != '.' && *p != '_'))
            break;
        while (*p == ' ' || *p == '-' || *p == '.' || *p == '_')
            p++;
        s = p;
    }
    if (!*s)
        s = tmp;
    for (char *p = s; *p; p++)
        if (*p == '_')
            *p = ' ';
    const char *r = strcmp(s, b) ? arena_str(a, s) : NULL;
    return r ? r : b;
}

/* the rows from from on that the screen can show, named at once: the
   list must not open under file names */
#define PL_NAME_NOW 24
static void pl_name_now(struct column *c, int from);

/* The pass that names the rest reads the rows themselves, and hashes
   them a slice a frame like it scans a slice a frame: hashing three
   thousand paths is 40 ms, which has no business in a button press when
   the rows on screen are named one by one anyway. */
static void plf_start(struct column *c)
{
    plf_stop();     /* a search open for another list is not this one's */
    plf.c = c;
    plf.n = plf.left = 0;
    plf.hashed = 0;
    plf.hashing = plf.on = true;
}

/* the titles a list was owed while the database's copy was out: its rows
   are there and stay where they are, their names alone were missing, so
   it is not read again */
void pl_name_late(struct column *c)
{
    if (!c->count)
        return;
    plf_start(c);
    pl_name_now(c, c->sel);
}

/* what a row needs before it is drawn and the press does not pay for:
   its name tidied, its folder's key for the cover it shares */
void pl_dress(struct arena *a, struct item *it)
{
    if (it->key)
        return;
    it->name = pl_pretty(a, it->file);
    it->key = dir_key(it->file);
}

static void pl_name_now(struct column *c, int from)
{
    db_col = c;
    int to = MIN(c->count, from + PL_NAME_NOW);
    for (int i = MAX(from, 0); i < to; i++)
        if (c->items[i].file)
            pl_dress(c->ar, &c->items[i]);
    if (!tagcache_is_in_ram())
        return;
    for (int i = MAX(from, 0); i < to; i++)
    {
        struct tagcache_search tcs;
        if (!c->items[i].file || !tagcache_find_index(&tcs, c->items[i].file))
            continue;
        pltrack_hit(&tcs, i);
        tagcache_search_finish(&tcs);
    }
}

/* the open playlist's tracks in its order; one pass over the database
   names them, the file's name standing in for the others */
bool load_pltracks(struct column *c)
{
    unsigned long t0 = NOW_US();
    struct plreader r;
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    int fd = open(pl_file, O_RDONLY);
    if (fd < 0)
        return false;
    char dir[MAX_PATH];
    strlcpy(dir, pl_file, sizeof(dir));
    *strrchr(dir, '/') = '\0';
    pl_open(&r, fd);
    while (c->count < PL_TRACKS && pl_line(&r, tcs_buf, sizeof(tcs_buf)))
    {
        if (tcs_buf[0] == '#')
            continue;
        struct item *it = arena_items(a, 1);
        /* a line already a path from the root is kept as it stands: it
           goes to the arena once, instead of through a buffer first */
        const char *file = it ? pl_keep(a, dir, tcs_buf, fn_buf, sizeof(fn_buf)) : NULL;
        if (!file)
        {
            if (it)
                a->items_used -= sizeof(struct item);
            break;
        }
        memset(it, 0, sizeof(*it));
        it->file = file;
        /* Its file's own name, a pointer into the path just stored: no
           copy, no tidying up, nothing per track that the press pays
           for. The slice pass tidies it and takes its folder's key, the
           rows on screen first. */
        const char *b = strrchr(it->file, '/');
        it->name = b ? b + 1 : it->file;
        it->idx = c->count;     /* its place in the file, kept when moved */
        c->count++;
    }
    int bytes = (int)lseek(fd, 0, SEEK_CUR);
    unsigned long file_us = NOW_US() - t0;
    close(fd);
    if (!c->count)
    {
        /* none yet: the way to some */
        struct item *it = arena_items(a, 1);
        if (!it)
            return false;
        memset(it, 0, sizeof(*it));
        it->name = "Add Tracks";
        it->sort = PT_ADD;
        c->count = 1;
        return true;
    }
    if (c->count && !db_blocked())
    {
        /* The pass that names every row walks the whole database once,
           103 ms of a button press for 4308 entries, and the screen
           shows a dozen rows of the three thousand. So the rows in view
           are named one by one -- a lookup walks the RAM copy's hashes,
           cheap beside a pass -- and the pass that names the rest goes
           a slice a frame (plf_step), as it already did with the
           database off the disk. */
        plf_start(c);
        unsigned long t1 = NOW_US();
        pl_name_now(c, 0);
        unsigned long nm_us = NOW_US() - t1, us = NOW_US() - t0;
        if (us > plload.us)
            plload = (struct plload){ us, file_us, nm_us, c->count, bytes };
    }
    return c->count > 0;
}

/* ---------- making playlists ---------- */
/* New Playlist; Add to Playlist, in a list's menu; Save as Playlist, in
   Up next's; Rename, Move and Delete, in a playlist's */

/* the file of a playlist named name.ext */
static void pl_name_path(const char *name, const char *ext, char *buf, size_t n)
{
    const char *pd = pl_dir();
    snprintf(buf, n, "%s%s%s.%s", pd, pd[strlen(pd) - 1] == '/' ? "" : "/",
                 name, ext);
}

/* whether the catalog already holds one named so */
static bool pl_exists(const char *name)
{
    char path[MAX_PATH];
    pl_name_path(name, "m3u8", path, sizeof(path));
    if (file_exists(path))
        return true;
    pl_name_path(name, "m3u", path, sizeof(path));
    return file_exists(path);
}

int pl_count(void)
{
    int n = 0;
    DIR *dir = opendir(pl_dir());
    if (dir)
    {
        struct dirent *de;
        while ((de = readdir(dir)))
            n += is_playlist((char *)de->d_name);
        closedir(dir);
    }
    return n;
}

/* list c of playlists, at level d, read again: on the one named sel, else
   on the one it was on, else on the same row */
static void pl_reload(struct column *c, int d, const char *sel)
{
    static char keep[MAX_PATH];
    int s = c->sel;
    if (!sel && s < c->count && c->items[s].sort != PL_NEW)
    {
        strlcpy(keep, c->items[s].name, sizeof(keep));
        sel = keep;
    }
    load_column(c);
    for (int i = 0; sel && i < c->count; i++)
        if (c->items[i].sort != PL_NEW && !strcmp(c->items[i].name, sel))
        {
            s = i;
            break;
        }
    col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
    header_for(d);
}

/* a playlist made, written, renamed or deleted: the lists of playlists read
   again, the current one on the one named sel if given; the tracks listed
   read again when it is their playlist that was written; home's count */
void pl_sync(const char *written, const char *sel)
{
    for (int d = 0; d <= depth; d++)
    {
        struct column *c = &cols[d];
        if (c->kind == K_PLAYLISTS && !c->pick)
            pl_reload(c, d, d == depth ? sel : NULL);
        else if (c->kind == K_PLTRACKS && written && !strcmp(pl_file, written))
        {
            int s = c->sel;
            psel.on = false;    /* its rows are others now */
            psel.moving = 0;
            load_column(c);
            col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
            header_for(d);
        }
    }
    n_playlists = pl_count();
}

bool pl_trim(const char *s, char *name)
{
    while (*s == ' ')
        s++;
    strlcpy(name, s, KB_MAX + 1);
    for (int n = strlen(name); n > 0 && name[n - 1] == ' '; n--)
        name[n - 1] = '\0';
    if (name[0] == '.')
    {
        toast_show(TK_ERROR, TI_KIND, "Can't start with a dot", NULL);
        return false;
    }
    return true;
}

/* the playlist named s made, empty and open to write; its name in name,
   its file in path (MAX_PATH). -1, said, when it can't be. */
static int pl_create(const char *s, char *name, char *path)
{
    if (!pl_trim(s, name))
        return -1;
    if (pl_exists(name))
    {
        toast_show(TK_ERROR, TI_KIND, "Already exists", name);
        return -1;
    }
    mkdir(pl_dir());
    pl_name_path(name, "m3u8", path, MAX_PATH);
    int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        toast_show(TK_ERROR, TI_KIND, "Couldn't create it", NULL);
    else
        pl_order_add(name, "m3u8");
    return fd;
}

bool pl_name_ok(const char *s)
{
    if (!s || !s[0] || s[0] == '.' || strlen(s) > KB_MAX)
        return false;
    for (; *s; s++)
        if (strchr("/\\:*?\"<>|", *s))
            return false;
    return true;
}

/* a new playlist's name: hint, when it can be one and is free; else the
   first free "Playlist N" */
const char *pl_new_name(const char *hint)
{
    static char name[KB_MAX + 1];
    if (pl_name_ok(hint) && !pl_exists(hint))
        return hint;
    int n = 1;
    do
        snprintf(name, sizeof(name), "Playlist %d", n++);
    while (pl_exists(name) && n < 1000);
    return name;
}

/* Add to Playlist: what the menu's row holds, a track, or an artist's, an
   album's, a genre's tracks. The playlists to choose from take the menu's
   place, in the top of its level's memory; those tracks are below. */
static struct {
    const char *file;           /* a track */
    struct column t;            /* or these */
    struct arena ta, pa;        /* the tracks', the playlists' */
    char src[MAX_PATH];         /* the playlist they are, if one */
} pick;

static const char *pick_at(int i) { return pick.file ? pick.file : pick.t.items[i].file; }
static int pick_n(void) { return pick.file ? 1 : pick.t.count; }

/* the n tracks of get() at the end of the playlist path, each on a line
   of its own; those it has already are left out, and counted in dup. How
   many went in, -1 when the file can't be written. */
int pl_append(const char *path, int n, const char *(*get)(int), int *dup)
{
    struct plreader r;
    char dir[MAX_PATH], ch = '\n';
    int have = 0, added = 0;
    *dup = 0;
    int fd = open(path, O_RDWR);
    if (fd < 0)
        return -1;
    strlcpy(dir, path, sizeof(dir));
    *strrchr(dir, '/') = '\0';
    pl_open(&r, fd);
    while (have < PL_TRACKS && pl_line(&r, tcs_buf, sizeof(tcs_buf)))
    {
        if (tcs_buf[0] == '#')
            continue;
        pl_resolve(dir, tcs_buf, fn_buf, sizeof(fn_buf));
        pl_hs[have++].h = path_hash(db_rel(fn_buf));
    }
    qsort(pl_hs, have, sizeof(pl_hs[0]), cmp_plhash);
    if (lseek(fd, 0, SEEK_END) > 0)
    {
        lseek(fd, -1, SEEK_END);
        if (read(fd, &ch, 1) != 1)      /* not knowing how it ends, */
        {                               /* nothing is put after it */
            close(fd);
            return -1;
        }
        lseek(fd, 0, SEEK_END);
    }
    if (ch != '\n' && ch != '\r')
        write(fd, "\n", 1);
    for (int i = 0; i < n; i++)
    {
        const char *f = get(i);
        uint32_t h = path_hash(db_rel(f));
        int lo = 0, hi = have;
        while (lo < hi)
        {
            int mid = (lo + hi) / 2;
            if (pl_hs[mid].h < h)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo < have && pl_hs[lo].h == h)
            (*dup)++;
        else
        {
            fdprintf(fd, "%s\n", f);
            added++;
        }
    }
    return close(fd) >= 0 ? added : -1;
}

/* what pl_append() did, said */
void added_toast(int added, int dup, const char *name)
{
    char t[32], d[40];
    if (added <= 0)
    {
        toast_show(added < 0 ? TK_ERROR : TK_INFO, TI_KIND,
                   added < 0 ? "Couldn't add to it" : "Already in playlist", name);
        return;
    }
    snprintf(t, sizeof(t), "Added %d track%s", added, added == 1 ? "" : "s");
    snprintf(d, sizeof(d), dup == 1 ? "%d was already there" : "%d were already there", dup);
    toast_show(TK_DONE, TI_KIND, t, dup ? d : name);
}

/* Select is over: the lists say so */
void psel_end(void)
{
    psel.on = false;
    psel.moving = 0;
    for (int d = 0; d <= depth; d++)
        if (cols[d].kind == K_PLTRACKS)
            header_for(d);
}

/* a playlist's tracks, their paths alone, in t's memory */
static bool pl_paths(const char *path, struct column *t)
{
    struct plreader r;
    struct arena *a = t->ar;
    char dir[MAX_PATH];
    a->items_used = a->str_used = 0;
    t->items = (struct item *)(void *)a->base;
    t->count = 0;
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return false;
    strlcpy(dir, path, sizeof(dir));
    *strrchr(dir, '/') = '\0';
    pl_open(&r, fd);
    while (pl_line(&r, tcs_buf, sizeof(tcs_buf)))
    {
        if (tcs_buf[0] == '#')
            continue;
        pl_resolve(dir, tcs_buf, fn_buf, sizeof(fn_buf));
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        memset(it, 0, sizeof(*it));
        it->file = arena_str(a, fn_buf);
        if (!it->file)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        t->count++;
    }
    close(fd);
    return t->count > 0;
}

void pick_open(void)
{
    struct column *c = &cols[depth - 1];
    struct arena *a = &arenas[depth];
    bool from_pl = c->kind == K_PLTRACKS, sel = from_pl && psel.on;
    bool track = (c->kind == K_TRACKS || from_pl) && !sel;
    size_t r = (track ? a->size : MIN(a->size / 4, (size_t)32 << 10)) & ~(size_t)15;
    pick.pa = (struct arena){ a->base + a->size - r, r, 0, 0 };
    pick.ta = (struct arena){ a->base, a->size - r, 0, 0 };
    memset(&pick.t, 0, sizeof(pick.t));
    pick.t.kind = K_TRACKS;
    pick.t.ar = &pick.ta;
    pick.file = track ? c->items[c->sel].file : NULL;
    pick.src[0] = '\0';
    if (sel)
    {
        /* the rows checked, as the list orders them */
        pick.t.items = arena_items(&pick.ta, psel.n);
        if (!pick.t.items)
            return;
        for (int i = 0; i < c->count; i++)
            if (psel_has(i))
                pick.t.items[pick.t.count++] = c->items[i];
    }
    else if (c->kind == K_PLAYLISTS)
    {
        /* a playlist's tracks, into another */
        pl_path(&c->items[c->sel], pick.src, sizeof(pick.src));
        if (!pl_paths(pick.src, &pick.t))
            return;
    }
    else if (!track)
    {
        cat_filters(c, c->sel, &pick.t);
        if (!load_column(&pick.t))
            return;
    }
    /* the menu turns into the playlists */
    scene_capture();
    cap_held = true;
    depth--;
    struct column *n = &cols[depth + 1];
    reset_column(n, depth + 1);
    n->ar = &pick.pa;
    n->kind = K_PLAYLISTS;
    n->pick = true;
    load_column(n);
    /* a playlist's tracks go to another one */
    const char *own = from_pl ? pl_file : pick.src;
    for (int i = 1; own[0] && i < n->count; i++)
    {
        pl_path(&n->items[i], fn_buf, sizeof(fn_buf));
        if (!strcasecmp(fn_buf, own))
        {
            memmove(&n->items[i], &n->items[i + 1], (n->count - i - 1) * sizeof(struct item));
            n->count--;
            break;
        }
    }
    if (n->count > 1)
        col_place(n, 1);    /* the first playlist, New Playlist above it */
    header_for(depth + 1);
    start_level(depth + 1, "add to playlist");
    cap_held = false;
}

/* the tracks at the end of the playlist of row it, on a line of their own */
void pick_add(const struct item *it)
{
    char path[MAX_PATH];
    int dup;
    pl_path(it, path, sizeof(path));
    int n = pl_append(path, pick_n(), pick_at, &dup);
    added_toast(n, dup, it->name);
    start_level(depth - 1, "back");
    pl_sync(path, NULL);
    psel_end();
}

/* the typed name, its spaces trimmed: a playlist of that name, empty and
   selected in the list; from Add to Playlist, with the tracks, and back on
   their list */
static bool pl_new_done(const char *s)
{
    char name[KB_MAX + 1], path[MAX_PATH];
    int fd = pl_create(s, name, path);
    if (fd < 0)
        return false;
    if (cols[depth].pick)
    {
        int dup;
        close(fd);
        int n = pl_append(path, pick_n(), pick_at, &dup);
        added_toast(n, dup, name);
        depth--;        /* the keyboard closes on the tracks' list */
        pl_sync(path, NULL);
        psel_end();
        return true;
    }
    close(fd);
    pl_sync(NULL, name);
    return true;
}

void pl_new_open(void)
{
    /* an album, an artist, a genre added: its name proposed */
    const char *hint = NULL;
    if (cols[depth].pick)
    {
        const struct column *up = &cols[depth - 1];
        if (up->kind != K_TRACKS && up->kind != K_PLTRACKS)
            hint = up->items[up->sel].name;
    }
    kb_open("New Playlist", pl_new_name(hint), true, pl_new_done);
}

/* the playlist under the menu named s; the menu done, the list on it */
static bool pl_rename_done(const char *s)
{
    struct column *c = &cols[depth - 1];
    const struct item *it = &c->items[c->sel];
    const char *ext = it->name + strlen(it->name) + 1;
    char name[KB_MAX + 1], from[MAX_PATH], to[MAX_PATH];
    if (!pl_trim(s, name))
        return false;
    if (strcmp(name, it->name))
    {
        /* FAT names are one in either case: a change of case is free */
        if (strcasecmp(name, it->name) && pl_exists(name))
        {
            toast_show(TK_ERROR, TI_KIND, "Already exists", name);
            return false;
        }
        pl_path(it, from, sizeof(from));
        pl_name_path(name, ext, to, sizeof(to));
        if (rename(from, to) < 0)
        {
            toast_show(TK_ERROR, TI_KIND, "Couldn't rename it", NULL);
            return false;
        }
        if (file_exists(PL_ORDER))
        {
            snprintf(to, sizeof(to), "%s.%s", name, ext);
            pl_order_write(c, c->sel, to);
        }
    }
    depth--;            /* the keyboard closes on the list */
    pl_sync(NULL, name);
    return true;
}

void pl_rename_open(void)
{
    const struct column *c = &cols[depth - 1];
    kb_open("Rename Playlist", c->items[c->sel].name, true, pl_rename_done);
}

/* the playlist under the menu deleted, the menu closed on the list */
void pl_delete(void)
{
    struct column *c = &cols[depth - 1];
    const struct item *it = &c->items[c->sel];
    char path[MAX_PATH];
    pl_path(it, path, sizeof(path));
    bool ok = remove(path) >= 0;
    toast_show(ok ? TK_DONE : TK_ERROR, TI_KIND, ok ? "Deleted" : "Couldn't delete it",
               it->name);
    if (ok && file_exists(PL_ORDER))
        pl_order_write(c, c->sel, NULL);
    start_level(depth - 1, "back");
    if (ok)
        pl_sync(NULL, NULL);
}

/* a playlist file's tracks, by their place in it: in pl_hs, free once a
   list is loaded, where each one's lines start (h) and end (i). A track's
   are the lines since the one before it, with its line breaks; the first
   one's, its #EXTINF lines and its own. */
struct plscan { int n, len; int32_t ls, run; char pfx[7]; bool in, brk; };

/* the line from s->ls ended at at */
static void pl_scan_end(struct plscan *s, int32_t at)
{
    s->in = s->brk = false;
    if (s->pfx[0] != '#')
    {
        if (s->n < PL_TRACKS)
        {
            pl_hs[s->n].h = s->n ? pl_hs[s->n - 1].i : s->run >= 0 ? s->run : s->ls;
            pl_hs[s->n].i = at;
            s->brk = true;
        }
        s->n++;
        s->run = -1;
    }
    else if (s->len == 7 && !strncasecmp(s->pfx, "#EXTINF", 7))
    {
        if (s->run < 0)
            s->run = s->ls;
    }
    else
        s->run = -1;
}

int pl_scan(int fd, int32_t *size)
{
    struct plscan s = { .run = -1 };
    int32_t pos = 0;
    int got;
    if (read(fd, pl_buf, 3) == 3 && !memcmp(pl_buf, "\xef\xbb\xbf", 3))
        pos = 3;
    if (lseek(fd, pos, SEEK_SET) != pos)
        return -1;
    while ((got = read(fd, pl_buf, PL_BUF)) > 0)
        for (int i = 0; i < got; i++, pos++)
        {
            char ch = pl_buf[i];
            if (ch == '\n' || ch == '\r')
            {
                if (s.in)
                    pl_scan_end(&s, pos + 1);
                else if (s.brk)
                    pl_hs[s.n - 1].i = pos + 1;
            }
            else if (!s.in)
            {
                s.in = true;
                s.ls = pos;
                s.pfx[0] = ch;
                s.len = 1;
            }
            else if (s.len < 7)
                s.pfx[s.len++] = ch;
        }
    if (got < 0)
        return -1;
    if (s.in)
        pl_scan_end(&s, pos);
    *size = pos;
    return MIN(s.n, PL_TRACKS);
}

bool pl_copy(int in, int out, int32_t from, int32_t to, bool nl)
{
    char last = '\n';
    if (lseek(in, from, SEEK_SET) != from)
        return false;
    while (from < to)
    {
        int n = read(in, pl_buf, MIN((int32_t)PL_BUF, to - from));
        if (n <= 0 || write(out, pl_buf, n) != n)
            return false;
        last = pl_buf[n - 1];
        from += n;
    }
    return !nl || last == '\n' || last == '\r' || write(out, "\n", 1) == 1;
}

/* the open playlist written again, its tracks in list c's order but row
   drop's, each with its lines; those past the list after them, what is
   around them where it was. The file is replaced: the core plays on from
   the one it has open, and finds its track again by name when resumed.
   Replaced by the rename alone, which takes the name before the old file
   loses it: cut anywhere, the playlist is the old one or the new one.

   Tracks that follow one another in the file as in the list are copied
   as one run: a track out or moved leaves three or four of them, where
   a copy track by track is a seek, a read and a write for each -- a
   second in the press for 3 017, measured. A run ends as its last track
   does, so the break owed to a last line without one is still given. */
bool pl_rewrite(const struct column *c, int drop)
{
    char tmp[MAX_PATH];
    int32_t size = 0;
    int in = open(pl_file, O_RDONLY);
    if (in < 0)
        return false;
    int n = pl_scan(in, &size), out = -1;
    bool ok = n > 0 && n >= c->count;    /* else changed since it was read */
    if (ok)
    {
        snprintf(tmp, sizeof(tmp), "%s.tmp", pl_file);
        out = open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        ok = out >= 0 && pl_copy(in, out, 0, pl_hs[0].h, false);
    }
    int32_t from = 0, to = 0;
    for (int j = 0; ok && j <= n; j++)
    {
        /* past the tracks, what follows the last of them */
        int t = j == n ? n - 1 : j < c->count ? c->items[j].idx : j;
        int32_t h = j == n ? pl_hs[t].i : (int32_t)pl_hs[t].h;
        if (j < n && (j == drop || (drop == DROP_SEL && psel_has(j))))
            continue;
        if (h != to)
        {
            ok = pl_copy(in, out, from, to, true);
            from = h;
        }
        to = j == n ? size : pl_hs[t].i;
    }
    ok = ok && pl_copy(in, out, from, to, true);
    if (out >= 0)
        ok = close(out) >= 0 && ok;
    close(in);
    ok = ok && rename(tmp, pl_file) >= 0;
    if (!ok && out >= 0)
        remove(tmp);
    return ok;
}

/* the track under the menu out of its playlist, or the tracks checked;
   the menu closed on the list */
void pl_track_remove(void)
{
    start_level(depth - 1, "back");
    if (!pl_rewrite(&cols[depth], psel.on ? DROP_SEL : cols[depth].sel))
        toast_show(TK_ERROR, TI_KIND, "Couldn't remove it", NULL);
    pl_sync(pl_file, NULL);
}

/* the selected row of c lifted, none above floor */
void lift_start(struct column *c, int floor)
{
    lift.c = c;
    lift.from = c->sel;
    lift.floor = floor;
}

/* the lifted row a place down or up; the list keeps it only once dropped */
void lift_step(int dir)
{
    struct column *c = lift.c;
    int k = c->sel, nk = k + dir;
    if (nk < lift.floor || nk >= c->count)
        return;
    /* Up next reads its rows as they come within reach (queue_step): one
       not read yet is not known to the list, and cannot change places */
    if (!c->items[k].name || !c->items[nk].name)
        return;
    struct item t = c->items[k];
    c->items[k] = c->items[nk];
    c->items[nk] = t;
    tick();
    select_row(c, nk);
}

/* the lifted row let go: where it is, or back where it was */
void lift_drop(bool keep)
{
    struct column *c = lift.c;
    int k = c->sel, f = lift.from;
    lift.c = NULL;
    if (keep)
        return;
    struct item t = c->items[k];
    if (k > f)
        memmove(&c->items[f + 1], &c->items[f], (k - f) * sizeof(t));
    else
        memmove(&c->items[k], &c->items[k + 1], (f - k) * sizeof(t));
    c->items[f] = t;
    select_row(c, f);
}

/* the tracks checked lifted as one row, where the first of them was: the
   others close up around it. They wait past the list's end, in its
   memory; the row takes the first one's cover, on the second's. */
static char grp_name[24], grp_sub[96];
void grp_lift(void)
{
    struct column *c = &cols[depth];
    struct arena *sa = &arenas[depth + 1];
    struct item *park = (struct item *)(void *)sa->base;
    int n = psel.n, m = c->count - n, p = -1, u = 0, s = 0;
    if (n * sizeof(struct item) > sa->size || !arena_items(c->ar, 1))
    {
        toast_show(TK_ERROR, TI_KIND, "Couldn't move them", NULL);
        return;
    }
    if (plf.c == c)
        plf_stop();
    for (int i = 0; i < c->count; i++)
        if (psel_has(i))
        {
            if (p < 0)
                p = u;
            park[s++] = c->items[i];
        }
        else
            c->items[u++] = c->items[i];
    memmove(&c->items[p + 1], &c->items[p], (m - p) * sizeof(struct item));
    memcpy(&c->items[m + 1], park, n * sizeof(struct item));
    struct item *b = &c->items[p];
    memset(b, 0, sizeof(*b));
    snprintf(grp_name, sizeof(grp_name), "%d tracks", n);
    grp_sub[0] = '\0';
    for (int i = 0; i < n && strlen(grp_sub) < sizeof(grp_sub) - 3; i++)
    {
        if (i)
            strlcat(grp_sub, ", ", sizeof(grp_sub));
        strlcat(grp_sub, park[i].name, sizeof(grp_sub));
    }
    b->name = grp_name;
    b->sub = grp_sub;
    b->file = park[0].file;
    b->key = park[0].key;
    if (n > 1)
    {
        b->file2 = park[1].file;
        b->key2 = park[1].key;
    }
    c->count = m + 1;
    psel.moving = n;
    col_place(c, p);
    lift_start(c, 0);
    header_for(depth);
}

/* dropped: the tracks go where their row is, in the file too; or nothing
   moved. The list is read again either way. */
static void grp_drop(bool keep)
{
    struct column *c = lift.c;
    int n = psel.moving, q = c->sel, m = c->count - 1;
    lift.c = NULL;
    if (keep)
    {
        struct item *park = (struct item *)(void *)arenas[depth + 1].base;
        memcpy(park, &c->items[m + 1], n * sizeof(struct item));
        memmove(&c->items[q + n], &c->items[q + 1], (m - q) * sizeof(struct item));
        memcpy(&c->items[q], park, n * sizeof(struct item));
        c->count = m + n;
        if (!pl_rewrite(c, -1))
            toast_show(TK_ERROR, TI_KIND, "Couldn't move them", NULL);
    }
    pl_sync(pl_file, NULL);
}

/* a playlist lifted, or a playlist's track: the wheel moves it among the
   others, under New Playlist; SELECT drops it there, MENU puts it back.
   Nothing else acts. */
bool pl_move_handle(long b)
{
    struct column *c = lift.c;
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rel = b & BUTTON_REL, rep = b & BUTTON_REPEAT;
    if ((base == BUTTON_SCROLL_FWD || base == BUTTON_SCROLL_BACK) && !rel)
        lift_step(base == BUTTON_SCROLL_FWD ? 1 : -1);
    else if (psel.moving)
    {
        if ((base == BUTTON_SELECT && !rel && !rep) || (base == BUTTON_MENU && rel))
        {
            grp_drop(base == BUTTON_SELECT);
            tick();
        }
    }
    else if (base == BUTTON_SELECT && !rel && !rep)
    {
        bool moved = c->sel != lift.from;
        lift_drop(true);
        if (moved && c->kind == K_PLAYLISTS)
            pl_order_write(c, -1, NULL);
        else if (moved)
        {
            if (!pl_rewrite(c, -1))
                toast_show(TK_ERROR, TI_KIND, "Couldn't move it", NULL);
            pl_sync(pl_file, NULL);
        }
        tick();
    }
    else if (base == BUTTON_MENU && rel)
    {
        lift_drop(false);
        tick();
    }
    return true;
}

/* Up next, as it plays, in a new playlist named s; its menu done. Not
   all of it written, the file goes and the keyboard stays. */
bool q_save_done(const char *s)
{
    char name[KB_MAX + 1], path[MAX_PATH];
    int fd = pl_create(s, name, path);
    if (fd < 0)
        return false;
    struct playlist_track_info info;
    int amount = playlist_amount(), first = playlist_get_first_index(NULL);
    bool ok = true;
    for (int i = 0; ok && i < amount; i++)
        if (playlist_get_track_info(NULL, (first + i) % amount, &info) >= 0)
            ok = fdprintf(fd, "%s\n", info.filename) == (int)strlen(info.filename) + 1;
    ok = close(fd) >= 0 && ok;
    if (!ok)
    {
        remove(path);
        toast_show(TK_ERROR, TI_KIND, "Couldn't save it", NULL);
        return false;
    }
    toast_show(TK_DONE, TI_KIND, "Playlist saved", name);
    qm_reset();
    pl_sync(NULL, NULL);
    return true;
}
