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

/* Where a column's rows come from: the database's tags, the podcast
   shows and their episodes, the audiobooks and their chapters. Each
   loader fills an arena and sorts it; what it costs is measured, the
   screen draws none of it.

   All of this runs on the interface's thread: the shared scratch
   buffers below are its own. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/loaders.h"
#include "shell/marks.h"
#include "metadata.h"
#include "cuesheet.h"
#include "shell/stats.h"

/* The interface's thread owns these: a loader runs on it, and nothing
   else writes them. One tag at a time, a path, a second line, and the
   search's set of seen keys. */
char tcs_buf[TAG_MAXLEN + 32];
char fn_buf[MAX_PATH];
char sub_buf[2 * TAG_MAXLEN + 8];
static uint32_t uniqbuf[8192];

/* unique tags point at no track, so the albums' artists come from a pass
   over the tracks: the first track found of each album names its artist */
static void album_artists(struct column *c)
{
    struct tagcache_search tcs;
    int left = c->count;
    if (!left || !tagcache_search(&tcs, tag_title))
        return;
    /* a filtered list's tracks only: another artist's album of the same
       name must not name this one's artist (nor key its cover) */
    add_filters(&tcs, c);
    while (left && tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!entry_tag(&tcs, tag_album, fn_buf, sizeof(fn_buf)))
            continue;
        int lo = 0, hi = c->count - 1, k = -1;     /* the list is sorted by name */
        while (lo <= hi)
        {
            int m = (lo + hi) / 2, r = strcasecmp(fn_buf, c->items[m].name);
            if (!r) { k = m; break; }
            if (r < 0) hi = m - 1; else lo = m + 1;
        }
        if (k < 0 || c->items[k].sub)
            continue;
        if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
            || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
            c->items[k].sub = arena_str(c->ar, sub_buf);
        if (!c->items[k].sub)
            c->items[k].sub = "";
        left--;
    }
    tagcache_search_finish(&tcs);
}


/* items grow from the arena start, strings from its end */
bool load_tags(struct column *c)
{
    static const int tag_of[] = {
        /* an artist is the one an album names (canonicalartist is the
           albumartist tag, the track's own artist where it is missing) */
        [K_ARTISTS] = tag_virt_canonicalartist, [K_ALBUMS] = tag_album,
        [K_GENRES] = tag_genre, [K_TRACKS] = tag_title,
    };
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    /* the second line: whose album, and for a genre's tracks which album;
       an artist's tracks, which only a menu loads, go album by album too */
    bool all_albums = c->kind == K_ALBUMS && !c->nfilt;
    bool genre_tracks = c->kind == K_TRACKS && c->nfilt
                        && (c->filt_tag[0] == tag_genre
                            || c->filt_tag[0] == tag_virt_canonicalartist);
    c->two = all_albums || genre_tracks;

    if (!tagcache_search(&tcs, tag_of[c->kind]))
        return false;
    add_filters(&tcs, c);
    if (c->nfilt)
        tagcache_search_set_uniqbuf(&tcs, uniqbuf, sizeof(uniqbuf));

    while (tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        memset(it, 0, sizeof(*it));
        it->name = arena_str(a, tcs.result);
        it->seek = tcs.result_seek;
        if (c->kind == K_TRACKS)
        {
            long disc = tagcache_get_numeric(&tcs, tag_discnumber);
            long trk = tagcache_get_numeric(&tcs, tag_tracknumber);
            it->sort = (disc > 0 ? disc : 0) * 1000 + (trk > 0 ? trk : 0);
            if (tagcache_retrieve(&tcs, tcs.idx_id, tag_filename, fn_buf, sizeof(fn_buf)))
            {
                it->file = arena_str(a, fn_buf);
                /* no title tag: the file's name, as Now Playing shows it */
                if (it->file && it->name && !strcmp(it->name, UNTAGGED))
                    it->name = strrchr(it->file, '/') + 1;
            }
        }
        if (genre_tracks)
        {
            /* the cover, keyed as a playlist's track keys it */
            if (entry_tag(&tcs, tag_album, fn_buf, sizeof(fn_buf)))
                it->key = album_key(fn_buf,
                    entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                    || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)) ? sub_buf : "");
            int n = entry_tag(&tcs, tag_artist, sub_buf, TAG_MAXLEN) ? (int)strlen(sub_buf) : 0;
            if (n)
                n += strlcpy(sub_buf + n, " \xc2\xb7 ", sizeof(sub_buf) - n);
            if (!entry_tag(&tcs, tag_album, sub_buf + n, sizeof(sub_buf) - n))
                sub_buf[n ? n - 4 : 0] = '\0';
            it->sub = arena_str(a, sub_buf);
        }
        if (!it->name || (c->kind == K_TRACKS && !it->file))
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        c->count++;
    }
    tagcache_search_finish(&tcs);
    if (c->kind == K_GENRES)
        genres_merge(c);
    qsort(c->items, c->count, sizeof(struct item),
              genre_tracks ? cmp_genre_track : c->kind == K_TRACKS ? cmp_track : cmp_name);
    if (c->kind == K_ALBUMS)
    {
        /* covers are keyed album and artist both: homonymous albums would
           otherwise share one cache slot, and one of their covers */
        album_artists(c);
        for (int i = 0; i < c->count; i++)
            c->items[i].key = album_key(c->items[i].name, c->items[i].sub);
    }
    return c->count > 0;
}

/* ---------- podcasts ---------- */
/* read as the core's Podcasts screen reads them: the database's files
   under /podcasts; a show is their album, else their folder; an episode is
   under way with a resume position, waiting when never played, and the
   playing one's position is live */
#define POD_SHOWS 64


/* database paths carry a volume specifier (/<HDD0>/...), playback paths
   don't */
const char *db_rel(const char *path)
{
#ifdef HAVE_MULTIVOLUME
    path_strip_volume(path, &path, false);
#endif
    return path;
}

bool is_episode(const char *path)
{
    return !strncasecmp(db_rel(path), "/podcasts/", 10);
}

void ep_read(struct tagcache_search *tcs, const char *path,
                    const struct mp3entry *cur, struct epinfo *e)
{
    long offset = tagcache_get_numeric(tcs, tag_lastoffset);
    e->at = tagcache_get_numeric(tcs, tag_lastelapsed);
    e->last = tagcache_get_numeric(tcs, tag_lastplayed);
    e->mtime = tagcache_get_numeric(tcs, tag_mtime);
    e->len = tagcache_get_numeric(tcs, tag_length);
    bool live = cur && !strcasecmp(db_rel(cur->path), db_rel(path));
    /* the playing episode marked played shows played while it plays on */
    bool marked = live && tcs->idx_id == tagtree_marked_played();
    int m = ep_mark_get(tcs->idx_id);
    if (m >= 0 && live && !marked)
    {
        ep_mark_drop(tcs->idx_id);  /* heard again: playback has the say */
        m = -1;
    }
    if (m >= 0 || marked)
    {
        e->at = 0;
        e->state = marked || m > 0 ? EP_DONE : EP_NEW;
        return;
    }
    if (live)
    {
        e->at = cur->elapsed;
        offset = 1;             /* under way, even in its first second */
        e->last = LONG_MAX;
    }
    e->state = e->at > 0 || offset > 0 ? EP_PROG
             : tagcache_get_numeric(tcs, tag_playcount) > 0 ? EP_DONE : EP_NEW;
}

static struct fwcache {
    struct fwlist l;
    bool ok;                        /* walked, the database unchanged */
    int total;                      /* the database's size then */
} fw_cache[FW_KINDS];

bool is_book_file(const char *path);
static bool fw_is(int kind, const char *path)
{
    return kind == FW_EP ? is_episode(path) : is_book_file(path);
}


/* a walk of the kind reads the disk: over every filename, its finds not
   held, or with the database not in RAM */
bool fw_cold(int kind)
{
    struct fwcache *fc = &fw_cache[kind];
    return !tagcache_is_in_ram() || !fc->ok
           || tagcache_get_stat()->total_entries != fc->total;
}

/* the database changed under them: every walk starts over */
void fw_forget(void)
{
    for (int k = 0; k < FW_KINDS; k++)
        fw_cache[k].ok = false;
}

/* l: where a walk over every file keeps its finds until it ends, the
   cache itself unless the walk spans frames (NULL) */
bool fw_begin(struct fwalk *w, int kind, struct tagcache_search *tcs, struct fwlist *l)
{
    struct fwcache *fc = &fw_cache[kind];
    if (!tagcache_search(tcs, tag_filename))
        return false;
    w->tcs = tcs;
    w->kind = kind;
    w->i = 0;
    w->total = tagcache_get_stat()->total_entries;
    w->cached = fc->ok && w->total == fc->total;
    w->done = false;
    if (w->cached)
    {
        fw_cached++;
        w->l = &fc->l;
        return true;
    }
    fw_full++;
    w->l = l ? l : &fc->l;
    if (w->l == &fc->l)
        fc->ok = false;             /* rewritten as it goes */
    w->l->n = 0;
    w->l->used = 0;
    w->l->full = false;
    return true;
}

/* the next file of the kind: its path in tcs_buf, the search on its
   entry. A walk over every file reads past those of the other kinds, a
   whole music library between two episodes: with later, it stops there
   once budget_us have passed since t0, says so, and the next call takes
   up from that file. */
bool fw_next_in(struct fwalk *w, unsigned long t0, unsigned long budget_us,
                       bool *later)
{
    struct tagcache_search *tcs = w->tcs;
    struct fwlist *l = w->l;
    if (w->cached)
    {
        if (w->i >= l->n)
            return false;
        strlcpy(tcs_buf, l->pool + l->off[w->i], sizeof(tcs_buf));
        tcs->idx_id = l->ids[w->i++];
        return true;
    }
    while (tagcache_get_next(tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!fw_is(w->kind, tcs_buf))
        {
            if (later && NOW_US() - t0 >= budget_us)
            {
                *later = true;
                return false;
            }
            continue;
        }
        size_t len = strlen(tcs_buf) + 1;
        if (l->n < FW_IDS && l->used + len <= FW_POOL)
        {
            l->ids[l->n] = tcs->idx_id;
            l->off[l->n] = l->used;
            memcpy(l->pool + l->used, tcs_buf, len);
            l->used += len;
            l->n++;
        }
        else
            l->full = true;
        return true;
    }
    w->done = true;
    return false;
}

bool fw_next(struct fwalk *w)
{
    return fw_next_in(w, 0, 0, NULL);
}

/* the search closed; a walk over every file that ran to its end, the
   database unchanged meanwhile, stands for the next ones */
void fw_end(struct fwalk *w)
{
    struct fwcache *fc = &fw_cache[w->kind];
    struct fwlist *l = w->l;
    tagcache_search_finish(w->tcs);
    if (w->cached || !w->done || l->full
        || tagcache_get_stat()->total_entries != w->total)
        return;
    if (l != &fc->l)
    {
        memcpy(fc->l.ids, l->ids, l->n * sizeof(int32_t));
        memcpy(fc->l.off, l->off, l->n * sizeof(uint16_t));
        memcpy(fc->l.pool, l->pool, l->used);
        fc->l.n = l->n;
        fc->l.used = l->used;
        fc->l.full = false;
    }
    fc->ok = true;
    fc->total = w->total;
}

/* ---------- cover keys ---------- */
uint32_t name_key(const char *s)
{
    if (!s || !s[0] || !strcmp(s, UNTAGGED))
        return 0;
    uint32_t h = 2166136261u;           /* FNV-1a */
    while (*s)
        h = (h ^ (unsigned char)*s++) * 16777619u;
    return h ? h : 1;
}

/* a music cover's cache key: the album and who made it, so two albums of
   the same name keep their own covers */
uint32_t album_key(const char *album, const char *artist)
{
    uint32_t k = name_key(album);
    uint32_t a = k ? name_key(artist) : 0;
    if (a)
    {
        k ^= a * 2654435761u;
        if (!k)
            k = 1;
    }
    return k;
}

/* a track's cover without its album's name: its folder's */
uint32_t dir_key(const char *path)
{
    char dir[MAX_PATH];
    strlcpy(dir, path, sizeof(dir));
    char *sl = strrchr(dir, '/');
    if (sl)
        *sl = '\0';
    return name_key(dir) ^ 0x80000000u;
}

/* the playing track's cover: its album, or its folder when untagged */
uint32_t track_key(const struct mp3entry *id3)
{
    uint32_t k = album_key(id3->album,
                           id3->albumartist ?: id3->artist);
    return k || !id3->path[0] ? k : dir_key(id3->path);
}

/* shows' and episodes' covers are looked for in their own order: keys of
   their own, apart from the albums' */
uint32_t pod_key(uint32_t k, uint32_t salt)
{
    k = (k ^ salt * 0x9e3779b1u) * 16777619u;
    return k ? k : 1;
}
uint32_t ep_key(const char *path) { return pod_key(name_key(db_rel(path)), 2); }

/* an episode without an album tag: its folder's show, or, loose in
   /Podcasts, its artist's, else the one show of the rest */
#define LOOSE_SHOW "Other episodes"
uint32_t ep_untagged(const char *path, const char *artist, char *buf, size_t n)
{
    char dir[MAX_PATH];
    strlcpy(dir, db_rel(path), sizeof(dir));
    *strrchr(dir, '/') = '\0';
    bool loose = !strcasecmp(dir, "/podcasts");
    if (loose && artist && artist[0] && artist[0] != '<')
    {
        if (buf)
            strlcpy(buf, artist, n);
        return pod_key(name_key(artist) ^ 0x40000000u, 1);
    }
    if (buf)
        strlcpy(buf, loose ? LOOSE_SHOW : strrchr(dir, '/') + 1, n);
    return pod_key(name_key(dir) ^ 0x80000000u, 1);
}

/* the show's name in buf; its key, which is its cover's too */
uint32_t ep_show(struct tagcache_search *tcs, const char *path, char *buf, size_t n)
{
    if (entry_tag(tcs, tag_album, buf, n))
        return pod_key(name_key(buf), 1);
    char artist[MAX_PATH];
    if (!entry_tag(tcs, tag_artist, artist, sizeof(artist)))
        artist[0] = '\0';
    return ep_untagged(path, artist, buf, n);
}

uint32_t book_of(const char *path, const char *album, char *buf, size_t n);
const char *id3_book_tag(const struct mp3entry *id3);

/* a track's cover key and, for an episode, its show's, which stands in
   when the episode embeds none; a book's file, its book's, as the books'
   list has it: not its album's, which another edition may share */
void track_cover(const struct mp3entry *id3, uint32_t *key, uint32_t *show)
{
    *show = 0;
    if (is_book_file(id3->path))
    {
        char title[8];
        *key = book_of(id3->path, id3_book_tag(id3), title, sizeof(title));
        return;
    }
    if (!is_episode(id3->path))
    {
        *key = track_key(id3);
        return;
    }
    *key = ep_key(id3->path);
    uint32_t k = name_key(id3->album);
    if (k)
    {
        *show = pod_key(k, 1);
        return;
    }
    *show = ep_untagged(id3->path, id3->artist, NULL, 0);
}

/* newest first: shows by their latest episode, episodes by date or, those
   under way, by when they were heard */
static int cmp_newest(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    return x->seek != y->seek ? (y->seek > x->seek ? 1 : -1) : strcasecmp(x->name, y->name);
}

int32_t clamp32(long v) { return v > INT32_MAX ? INT32_MAX : (int32_t)v; }

/* the shows, led by the episodes under way when there are any, under the
   cover of the one heard last */
int shows_unread;
bool load_shows(struct column *c)
{
    static short unread[POD_SHOWS], total[POD_SHOWS];
    /* In Progress's stack: the two episodes heard last, as its list
       opens on them */
    static char ip_path[2][MAX_PATH];
    uint32_t ip_key[2] = { 0, 0 };
    long ip_last[2] = { LONG_MIN, LONG_MIN };
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    char buf[48];
    struct fwalk w;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    if (!arena_items(a, 1) || !fw_begin(&w, FW_EP, &tcs, NULL))
        return false;
    int n = 1, prog = 0;            /* row 0: those under way */
    shows_unread = 0;
    while (fw_next(&w))
    {
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        prog += e.state == EP_PROG;
        uint32_t key = ep_show(&tcs, tcs_buf, sub_buf, sizeof(sub_buf));
        int k = 1;
        while (k < n && c->items[k].key != key)
            k++;
        if (k == n)
        {
            struct item *it = n <= POD_SHOWS ? arena_items(a, 1) : NULL;
            if (!it)
                continue;
            memset(it, 0, sizeof(*it));
            it->name = arena_str(a, sub_buf);
            it->file = arena_str(a, tcs_buf);
            it->key = key;
            it->sort = k - 1;
            it->seek = INT32_MIN;
            unread[k - 1] = total[k - 1] = 0;
            if (!it->name || !it->file)
            {
                a->items_used -= sizeof(struct item);
                continue;
            }
            n++;
        }
        struct item *it = &c->items[k];
        it->seek = MAX(it->seek, clamp32(e.mtime));
        unread[it->sort] += e.state == EP_NEW;
        total[it->sort]++;
        shows_unread += e.state == EP_NEW;
        if (e.state == EP_PROG && e.last > ip_last[1])
        {
            int s = e.last > ip_last[0] ? 0 : 1;
            if (!s)
            {
                ip_last[1] = ip_last[0];
                ip_key[1] = ip_key[0];
                strcpy(ip_path[1], ip_path[0]);
            }
            ip_last[s] = e.last;
            ip_key[s] = key;
            strlcpy(ip_path[s], tcs_buf, MAX_PATH);
        }
    }
    fw_end(&w);
    for (int k = 1; k < n; k++)
    {
        struct item *it = &c->items[k];
        int u = unread[it->sort], t = total[it->sort];
        if (u)
            snprintf(buf, sizeof(buf), "%d unplayed", u);
        else
            snprintf(buf, sizeof(buf), "%d episode%s", t, t == 1 ? "" : "s");
        it->sub = arena_str(a, buf);
    }
    struct item *ip = &c->items[0];
    memset(ip, 0, sizeof(*ip));
    if (prog)
    {
        ip->key = ip_key[0];
        ip->file = arena_str(a, ip_path[0]);
        if (prog > 1 && (ip->file2 = arena_str(a, ip_path[1])))
            ip->key2 = ip_key[1];
        ip->sort = -1;                  /* not a show */
    }
    qsort(c->items + 1, n - 1, sizeof(struct item), cmp_newest);
    if (prog)
    {
        ip->name = "In Progress";
        snprintf(buf, sizeof(buf), "%d episode%s", prog, prog == 1 ? "" : "s");
        ip->sub = arena_str(a, buf);
        c->count = n;
    }
    else
    {
        memmove(c->items, c->items + 1, (n - 1) * sizeof(struct item));
        a->items_used -= sizeof(struct item);
        c->count = n - 1;
    }
    return c->count > 0;
}

/* a show's episodes, or (show 0) those under way across the shows */
bool load_episodes(struct column *c)
{
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    char buf[96];
    struct fwalk w;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    if (!fw_begin(&w, FW_EP, &tcs, NULL))
        return false;
    while (fw_next(&w))
    {
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        uint32_t key = ep_show(&tcs, tcs_buf, sub_buf, sizeof(sub_buf));
        if (c->show ? key != c->show : e.state != EP_PROG)
            continue;
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        memset(it, 0, sizeof(*it));
        it->file = arena_str(a, tcs_buf);
        it->name = entry_tag(&tcs, tag_title, fn_buf, sizeof(fn_buf))
                   ? arena_str(a, fn_buf) : it->file ? strrchr(it->file, '/') + 1 : NULL;
        it->key = key;
        it->sort = e.state;
        it->idx = tcs.idx_id;
        it->len = clamp32(e.len);
        it->at = clamp32(e.at);
        it->seek = clamp32(c->show ? e.mtime : e.last);
        /* under way: how long is left; across the shows, whose it is */
        int m = 0;
        if (!c->show)
            m = snprintf(buf, sizeof(buf), "%s \xc2\xb7 ", sub_buf);
        m = MIN(m, (int)sizeof(buf) - 1);
        if (e.state == EP_PROG)
            snprintf(buf + m, sizeof(buf) - m, "%ld min left", ms_min(e.len - e.at));
        else if (e.state == EP_DONE)
            snprintf(buf + m, sizeof(buf) - m, "Played");
        else
            snprintf(buf + m, sizeof(buf) - m, "%ld min", ms_min(e.len));
        it->sub = arena_str(a, buf);
        if (!it->name || !it->file || !it->sub)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        c->count++;
    }
    fw_end(&w);
    qsort(c->items, c->count, sizeof(struct item), cmp_newest);
    return c->count > 0;
}

/* ---------- audiobooks ---------- */
/* the database's files under /audiobooks. A book is their album, else
   their folder; an .m4b is a book of its own whatever its album, so is a
   file without one right in /audiobooks. Its chapters are its files in
   track order or, for a book of one file, the chapters the file holds,
   embedded or in a .cue beside it, as playback reads them. Chapters and
   books are under way, waiting or played as episodes are. */

/* the chapters of the book playing or last started, which Now Playing
   names and skips between */
struct column bcol;
static char bk_mem[32 * 1024] __attribute__((aligned(16)));
struct arena barena = { bk_mem, sizeof(bk_mem), 0, 0 };

bool is_book_file(const char *path)
{
    return !strncasecmp(db_rel(path), "/audiobooks/", 12);
}

/* a file straight in /Podcasts or /Audiobooks, in no folder of its own */
bool loose_file(const char *path)
{
    path = db_rel(path);
    const char *sl = strrchr(path, '/');
    int n = sl - path;
    return (n == 9 && !strncasecmp(path, "/podcasts", 9))
        || (n == 11 && !strncasecmp(path, "/audiobooks", 11));
}

static bool is_m4b(const char *path)
{
    const char *dot = strrchr(path, '.');
    return dot && !strcasecmp(dot, ".m4b");
}

/* a file's book: its key, which is its cover's too, and its title in buf;
   album is the tag that names it (entry_book, id3_book_tag) */
uint32_t book_of(const char *path, const char *album, char *buf, size_t n)
{
    char dir[MAX_PATH];
    path = db_rel(path);
    strlcpy(dir, path, sizeof(dir));
    char *sl = strrchr(dir, '/');
    *sl = '\0';
    bool tagged = album && album[0];
    bool own = is_m4b(path) || (!tagged && !strcasecmp(dir, "/audiobooks"));
    if (tagged)
        strlcpy(buf, album, n);
    else if (own)
    {
        strlcpy(buf, sl + 1, n);
        char *dot = strrchr(buf, '.');
        if (dot && dot != buf)
            *dot = '\0';
    }
    else
        strlcpy(buf, strrchr(dir, '/') + 1, n);
    if (own)
        return pod_key(name_key(path), 4);
    if (tagged)
        return pod_key(name_key(album), 3);
    return pod_key(name_key(dir) ^ 0x80000000u, 3);
}

/* a book file loose in /Audiobooks without an album tag is named by its
   title, which the chapters of one book share: they come together, and
   chapters titled each their own stay books of one file */
static bool book_by_title(const char *path)
{
    return loose_file(path) && !is_m4b(path);
}

const char *id3_book_tag(const struct mp3entry *id3)
{
    if (id3->album && id3->album[0])
        return id3->album;
    return book_by_title(id3->path) ? id3->title : NULL;
}

/* book_of for the entry under tcs; the tag is read into sub_buf */
uint32_t entry_book(struct tagcache_search *tcs, const char *path,
                           char *buf, size_t n)
{
    bool named = entry_tag(tcs, tag_album, sub_buf, sizeof(sub_buf))
        || (book_by_title(path)
            && entry_tag(tcs, tag_title, sub_buf, sizeof(sub_buf)));
    return book_of(path, named ? sub_buf : NULL, buf, n);
}

/* "3 h 22 min", "3 h", "45 min" */
void min_str(char *buf, size_t n, long m)
{
    if (m < 60)
        snprintf(buf, n, "%ld min", m);
    else if (m % 60)
        snprintf(buf, n, "%ld h %ld min", m / 60, m % 60);
    else
        snprintf(buf, n, "%ld h", m / 60);
}

void dur_str(char *buf, size_t n, long ms)
{
    min_str(buf, n, ms_min(ms));
}

/* under way first, the one heard last on top, then by title */
static int cmp_books(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    int px = x->sort == EP_PROG, py = y->sort == EP_PROG;
    if (px != py)
        return py - px;
    if (px && x->seek != y->seek)
        return y->seek > x->seek ? 1 : -1;
    return strcasecmp(x->name, y->name);
}

/* the books, each with how long is left of how long it is; under way
   when some of it was heard and some not to its end */
bool load_books(struct column *c)
{
    static unsigned char heard[BOOKS_MAX];  /* bit 0: a file heard, 1: one not played */
    struct tagcache_search tcs;
    struct fwalk w;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    if (!fw_begin(&w, FW_BOOK, &tcs, NULL))
        return false;
    while (fw_next(&w))
    {
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        uint32_t key = entry_book(&tcs, tcs_buf, fn_buf, sizeof(fn_buf));
        int k = 0;
        while (k < c->count && c->items[k].key != key)
            k++;
        if (k == c->count)
        {
            struct item *it = k < BOOKS_MAX ? arena_items(a, 1) : NULL;
            if (!it)
                continue;
            memset(it, 0, sizeof(*it));
            it->name = arena_str(a, fn_buf);
            it->file = arena_str(a, tcs_buf);
            if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
                it->sub = arena_str(a, sub_buf);
            it->key = key;
            it->seek = INT32_MIN;
            heard[k] = 0;
            if (!it->name || !it->file)
            {
                a->items_used -= sizeof(struct item);
                continue;
            }
            c->count++;
        }
        struct item *it = &c->items[k];
        long left = e.state == EP_DONE ? 0 : e.state == EP_PROG ? MAX(0, e.len - e.at) : e.len;
        it->len = clamp32((long)it->len + left);
        it->at = clamp32((long)it->at + e.len);
        heard[k] |= (e.state != EP_NEW) | (e.state != EP_DONE) << 1;
        if (e.state != EP_NEW)
            it->seek = MAX(it->seek, clamp32(e.last));
    }
    fw_end(&w);
    for (int k = 0; k < c->count; k++)
        c->items[k].sort = !(heard[k] & 1) ? EP_NEW : !(heard[k] & 2) ? EP_DONE : EP_PROG;
    qsort(c->items, c->count, sizeof(struct item), cmp_books);
    return c->count > 0;
}

/* names with their numbers compared as numbers: "(3)" before "(10)" */
static int nat_cmp(const char *a, const char *b)
{
#define IS_DIGIT(ch) ((ch) >= '0' && (ch) <= '9')
#define LOWER(ch) ((ch) >= 'A' && (ch) <= 'Z' ? (ch) | 0x20 : (ch))
    while (*a && *b)
    {
        if (IS_DIGIT(*a) && IS_DIGIT(*b))
        {
            while (*a == '0') a++;
            while (*b == '0') b++;
            int la = 0, lb = 0;
            while (IS_DIGIT(a[la])) la++;
            while (IS_DIGIT(b[lb])) lb++;
            if (la != lb)
                return la - lb;
            int r = strncmp(a, b, la);
            if (r)
                return r;
            a += la;
            b += lb;
            continue;
        }
        int ca = LOWER((unsigned char)*a), cb = LOWER((unsigned char)*b);
        if (ca != cb)
            return ca - cb;
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
#undef IS_DIGIT
#undef LOWER
}

/* by disc and track, held in seek until sorted, then by file name */
static int cmp_chapters(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    if (x->seek != y->seek)
        return x->seek < y->seek ? -1 : 1;
    return nat_cmp(strrchr(x->file, '/') + 1, strrchr(y->file, '/') + 1);
}

/* a book of one file: the chapters it holds in its row's place, the
   file's state cut at them. Without two chapters, the row stays. The
   file's chapters are read once: read again at each walk's end, they
   held the disk up to 0.7 s behind the audio buffering on device. */
static void file_chapters(struct column *c)
{
    static struct mp3entry id3;
    static struct cuesheet cue;
    static char cue_of[MAX_PATH];   /* the file cue and id3 are of */
    static bool cue_ok;
    struct cuesheet_file cf;
    struct item one = c->items[0];
    if (strcmp(cue_of, one.file))
    {
        int fd = open(one.file, O_RDONLY);
        if (fd < 0)
            return;
        bool ok = get_metadata(&id3, fd, one.file);
        close(fd);
        cue_ok = ok && look_for_cuesheet_file(&id3, &cf) && parse_cuesheet(&cf, &cue);
        strlcpy(cue_of, one.file, sizeof(cue_of));
    }
    if (!cue_ok || cue.track_count < 2 || !arena_items(c->ar, cue.track_count - 1))
        return;
    long flen = one.len > 0 ? one.len : (long)id3.length;
    char buf[24];
    c->count = cue.track_count;
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        long start = cue.tracks[i].offset;
        long end = i + 1 < c->count ? (long)cue.tracks[i + 1].offset : flen;
        *it = one;
        it->seek = clamp32(start);
        it->len = clamp32(MAX(0, end - start));
        const char *t = cue_str(&cue, cue.tracks[i].title);
        if (!t[0])
        {
            snprintf(buf, sizeof(buf), "Chapter %d", i + 1);
            t = buf;
        }
        it->name = arena_str(c->ar, t);
        if (!it->name)
            it->name = "?";
        it->sort = one.sort != EP_PROG ? one.sort
                 : one.at >= end ? EP_DONE : one.at >= start ? EP_PROG : EP_NEW;
        it->at = it->sort == EP_PROG ? clamp32(one.at - start) : 0;
    }
}

/* the chapters of book c->show, its title and author */
bool load_chapters(struct column *c)
{
    struct tagcache_search tcs;
    struct fwalk w;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    char buf[24];
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    c->title = c->author = NULL;
    if (!fw_begin(&w, FW_BOOK, &tcs, NULL))
        return false;
    while (fw_next(&w))
    {
        if (entry_book(&tcs, tcs_buf, fn_buf, sizeof(fn_buf)) != c->show)
            continue;
        if (!c->title)
        {
            c->title = arena_str(a, fn_buf);
            if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
                c->author = arena_str(a, sub_buf);
        }
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        memset(it, 0, sizeof(*it));
        it->file = arena_str(a, tcs_buf);
        it->name = entry_tag(&tcs, tag_title, fn_buf, sizeof(fn_buf))
                   ? arena_str(a, fn_buf) : it->file ? strrchr(it->file, '/') + 1 : NULL;
        long disc = tagcache_get_numeric(&tcs, tag_discnumber);
        long trk = tagcache_get_numeric(&tcs, tag_tracknumber);
        it->seek = (disc > 0 ? disc : 0) * 1000 + (trk > 0 ? trk : 0);
        it->key = c->show;
        it->sort = e.state;
        it->len = clamp32(e.len);
        it->at = clamp32(e.at);
        it->idx = e.state == EP_NEW ? INT32_MIN : clamp32(e.last);
        if (!it->name || !it->file)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        c->count++;
    }
    fw_end(&w);
    qsort(c->items, c->count, sizeof(struct item), cmp_chapters);
    for (int i = 0; i < c->count; i++)
        c->items[i].seek = -1;      /* a whole file: no place in it */
    if (c->count == 1)
        file_chapters(c);
    /* files all titled alike, the book's name often: numbered instead */
    bool same = c->count > 1;
    for (int i = 1; same && i < c->count; i++)
        same = !strcmp(c->items[i].name, c->items[0].name);
    for (int i = 0; same && i < c->count; i++)
    {
        snprintf(buf, sizeof(buf), "Chapter %d", i + 1);
        const char *s = arena_str(a, buf);
        if (s)
            c->items[i].name = s;
    }
    return c->count > 0;
}

/* bcol takes book key's chapters */
void bcol_load(uint32_t key)
{
    memset(&bcol, 0, sizeof(bcol));
    bcol.kind = K_CHAPTERS;
    bcol.ar = &barena;
    bcol.show = key;
    if (!load_chapters(&bcol))
        bcol.count = 0;
}

/* bcol takes a column of chapters, its strings copied */
void bcol_copy(const struct column *s)
{
    struct arena *a = &barena;
    a->items_used = a->str_used = 0;
    bcol = *s;
    bcol.ar = a;
    bcol.count = 0;
    bcol.items = arena_items(a, s->count);
    if (!bcol.items)
        return;
    bcol.title = s->title ? arena_str(a, s->title) : NULL;
    bcol.author = s->author ? arena_str(a, s->author) : NULL;
    for (int i = 0; i < s->count; i++)
    {
        struct item *it = &bcol.items[i];
        *it = s->items[i];
        it->name = arena_str(a, it->name);
        it->file = i && !strcmp(s->items[i].file, s->items[i - 1].file)
                   ? bcol.items[i - 1].file : arena_str(a, it->file);
        if (!it->name || !it->file)
            break;
        bcol.count++;
    }
}

/* the chapter of c at el ms into the playing file, or -1 when that is
   none of c's */
int chapter_at(const struct column *c, const struct mp3entry *cur, long el)
{
    if (!cur || !c->count)
        return -1;
    const char *path = db_rel(cur->path);
    if (c->items[0].seek >= 0)
    {
        if (strcasecmp(db_rel(c->items[0].file), path))
            return -1;
        int k = 0;
        while (k + 1 < c->count && c->items[k + 1].seek <= el)
            k++;
        return k;
    }
    for (int k = 0; k < c->count; k++)
        if (!strcasecmp(db_rel(c->items[k].file), path))
            return k;
    return -1;
}

/* c's chapters as playback stands: the playing one under way and, in a
   file of chapters, those before it played and those after waiting. Its
   index, or -1 when none plays */
int book_live_at(struct column *c, const struct mp3entry *cur)
{
    long el = cur ? (long)cur->elapsed : 0;
    int k = chapter_at(c, cur, el);
    if (k < 0)
        return -1;
    if (c->items[0].seek < 0)
    {
        c->items[k].sort = EP_PROG;
        c->items[k].at = clamp32(el);
        return k;
    }
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        it->sort = i < k ? EP_DONE : i > k ? EP_NEW : EP_PROG;
        it->at = i == k ? clamp32(el - it->seek) : 0;
    }
    return k;
}

long book_left(const struct column *c)
{
    long left = 0;
    for (int i = 0; i < c->count; i++)
    {
        const struct item *it = &c->items[i];
        left += it->sort == EP_DONE ? 0 : it->sort == EP_PROG ? MAX(0, it->len - it->at) : it->len;
    }
    return left;
}

/* how long a book or a chapter lasts, has left, or that it was heard */
void left_str(char *buf, size_t n, int state, long ms, bool book)
{
    if (state == EP_DONE)
    {
        strlcpy(buf, book ? "Finished" : "Played", n);
        return;
    }
    dur_str(buf, n, ms);
    if (state == EP_PROG)
        strlcat(buf, " left", n);
}

/* the second line of a row; books and chapters say where they stand,
   which playback moves, so theirs is made as it is drawn */
const char *row_sub(const struct column *c, const struct item *it, char *buf, size_t n)
{
    if (c->kind == K_CHAPTERS)
    {
        left_str(buf, n, it->sort, it->sort == EP_PROG ? it->len - it->at : it->len, false);
        return buf;
    }
    if (c->kind != K_BOOKS)
        return it->sub;
    int m = 0;
    if (it->sub && it->sub[0])
        m = MIN(snprintf(buf, n, "%s \xc2\xb7 ", it->sub), (int)n - 1);
    left_str(buf + m, n - m, it->sort, it->len, true);
    return buf;
}
