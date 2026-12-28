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

/* The covers, and the loader thread that makes them. A cover is decoded
   once, to a 140 px square, a 32 px thumbnail and a full-screen one,
   each cached on disk; later visits only read them back. The thread also
   carries the work that must not touch the screen's timing: the grid's
   album walk, the home panels' snapshot, and the watch on the database
   being built. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/art.h"
#include "shell/widgets.h"
#include "storage.h"
#include "png_load.h"
#include "shell/stats.h"
#include "shell/playlists.h"

/* ---------- album art ---------- */
/* A cover is decoded once, by a background thread, to a 140 px square and a
   32 px thumbnail; both go to a cache on disk, so later visits only read
   them back. The thread runs between frames: Rockbox's JPEG decoder and
   scaler yield after every row of blocks, so a decode only ever takes a
   slice of a frame. Keys are the album's name; "<Untagged>" has none. */

/* the lead of a list's labels: the thumbnail, wider by the stack's
   offsets where a row has one */
int lead_w(const struct column *c)
{
    int th = thumbs_in(c) ? THUMB_S + THUMB_GAP : 0;
    if (c->kind == K_PLAYLISTS || c->recent || ip_row(c, 0))
        th += STACK_DW;
    return th;
}

#define THUMB_PX    (THUMB_S * THUMB_S)
#define ART_DIR     ROCKBOX_DIR "/covers"
#define ART_IDX     ART_DIR "/art.idx"
#define ART_BIG     ART_DIR "/art140.dat"
#define ART_THUMB   ART_DIR "/art32.dat"
#define ART_MAGIC   0x4d415254ul        /* "MART" */
#define ART_VERSION 2
#define IDX_MAX     4096
#define THUMB_SLOTS 96
/* an artist's albums have their covers read ahead into RAM, nearest the
   selection first: the cover is there as the wheel passes over them */
/* two on screen, the playing track's, one spare; an artist's albums */
#define BIG_SLOTS   (4 + ALBUM_AHEAD)
#define WANT_THUMBS 12
#define PREFETCH    40      /* rows each side of the selection; < THUMB_SLOTS / 2 */
/* a decode's memory: its output and the decoder's own. A progressive JPEG
   is read at 1/4 scale where its coefficients fit beside the output, else
   at 1/8; this much keeps 1/4 for home's cover up to the core's limit
   (1600 px), where 1/8 would be scaled up to the panel. */
/* home's cover fills the panel's height. Decoding one at that size takes
   a second at rest and two to four as a track starts, when the disk and
   the CPU are the playback's (measured on device): longer than the way
   back to home. So the covers are kept at that size too, in a cache of
   their own; a track starting reads its cover back, and the loader fills
   the cache ahead, album by album, while nothing is pressed. */
#define HERO_PX     (HERO_S * HERO_S)
#define ART_HBIG    ART_DIR "/art240.dat"
#define ART_HIDX    ART_DIR "/art240.idx"
#define HERO_SLOTS  2048    /* 115 KB each */
#define HX_IDLE     5000000ul   /* us without a press before the filling */
/* home's Music grid: its tiles, pooled; the pool holds every cell and the
   incoming faces of up to three flips */

struct idxhdr { uint32_t magic, version, big, thumb; };
/* v: slot << 1 | has art; sig: the source the cover came from, its file
   and size. In RAM, v's top bit says the source was looked at again this
   session; a key with no cover is held there only, and in the file a
   later entry stands over an earlier one, a key's with no art drops it. */
struct idxent { uint32_t key, v, sig; };
#define IDX_CHECKED 0x80000000u
#define IDX_SLOT(v) ((int)(((v) & ~IDX_CHECKED) >> 1))
struct artslot { uint32_t key; unsigned long t, used; };
/* the path is the want's own: the drawing code's strings live in column
   arenas that are recycled while the loader still holds the want, and a
   stale pointer once decoded another row's cover into this key's cache
   slot (covers swapped at random, kept across sessions) */
struct artwant { uint32_t key; int32_t seek; int how; char path[MAX_PATH]; };

static void want_set(struct artwant *w, uint32_t key, int32_t seek,
                     const char *path, int how)
{
    w->key = key;
    w->seek = seek;
    w->how = how;
    rb->strlcpy(w->path, path ? path : "", sizeof(w->path));
}

static struct idxent *aidx;             /* sorted by key */
static int aidx_n, art_slots;
static fb_data *thumb_px, *big_px, *art_tmp, *thumb_tmp;
static fb_data *scaled_px;      /* the last cover scaled at rest */
static uint32_t scaled_key;     /* whose */
static fb_data *hero_px;
static fb_data *hero_tmp;       /* a cover decoded for the cache alone */
static struct artslot hero;             /* key 0: nothing in hero_px */
/* the full-size cache's index: slot i of the data is key i, 0 for none.
   A cover whose source changed is dropped with art_forget, as its 140 px
   one is decoded anew. done: the albums the filling went through to the
   end. */
struct hxhdr { uint32_t magic, size, done; };
/* the full-size covers' own: those decoded before ART_SCRATCH held a
   progressive JPEG's coefficients at 1/4 were scaled up from 1/8, and the
   cache is filled anew */
#define HX_MAGIC    (ART_MAGIC + 1)
static uint32_t *hx;
static int hx_n;
static uint32_t hx_done;
static struct {
    int rd, dec, st, st_bad;
    unsigned long rd_max, dec_max, st_max;
} hst;
/* the playing track's cover, never let go of by the cache's covers in
   RAM: home shows it at once, whatever the lists read in meanwhile */
static uint32_t art_pin;
static struct artwant want_hero;
static bool hero_wanted;
static uint32_t hero_none;              /* the last key that had no cover */
static char *art_scratch;
static struct artslot thumbs[THUMB_SLOTS], bigs[BIG_SLOTS];
static unsigned long art_frame = 16;    /* frames drawn, for the LRU */
unsigned long art_arrival;       /* when the last cover came in */
static struct artwant want_big[2], want_th[WANT_THUMBS];
static int n_want_big, n_want_th;
bool art_idle;
static bool art_poked;
bool art_quit;
static struct event_queue art_q;
unsigned int art_tid;

/* a cover the screen waits for, read back from its cache: the read is
   made at the interface's priority. At the loader's own, the lowest, a
   thread that yields waiting for the drive is passed over sixteen times
   for each turn it takes while the interface has work (the scheduler's
   rule for a lower priority), and the cover comes that much later. */
void art_urgent(bool on)
{
#ifdef HAVE_PRIORITY_SCHEDULING
    if (art_tid)
        rb->thread_set_priority(art_tid, on ? PRIORITY_USER_INTERFACE : PRIORITY_BACKGROUND);
#else
    (void)on;
#endif
}

static long art_stack[0x4000 / sizeof(long)];
static int art_fd_idx = -1, art_fd_big = -1, art_fd_th = -1;
static struct mp3entry art_id3;
static char art_path[MAX_PATH], art_img[MAX_PATH];
static struct {
    int dec, none, rd, again;
    int kept, same, redo;       /* "no cover" answers of earlier sessions */
    int probed;                 /* files read looking for an embedded picture */
    unsigned long none_max;     /* the longest lookup that found none */
    unsigned long dec_max, dec_sum, rd_max, rd_sum;
} ast;

uint32_t name_key(const char *s)
{
    if (!s || !s[0] || !rb->strcmp(s, UNTAGGED))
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

/* the playing track's cover: its album, or its folder when untagged */
uint32_t track_key(const struct mp3entry *id3)
{
    uint32_t k = album_key(id3->album,
                           id3->albumartist ?: id3->artist);
    if (k || !id3->path[0])
        return k;
    char dir[MAX_PATH];
    rb->strlcpy(dir, id3->path, sizeof(dir));
    char *sl = rb->strrchr(dir, '/');
    if (sl)
        *sl = '\0';
    return name_key(dir) ^ 0x80000000u;
}

static int idx_find(uint32_t key)
{
    int lo = 0, hi = aidx_n - 1;
    while (lo <= hi)
    {
        int m = (lo + hi) / 2;
        if (aidx[m].key == key)
            return m;
        if (aidx[m].key < key) lo = m + 1; else hi = m - 1;
    }
    return -1;
}

/* key's entry set, added when it has none */
static void idx_set(uint32_t key, uint32_t v, uint32_t sig)
{
    int i = idx_find(key);
    if (i < 0)
    {
        if (aidx_n >= IDX_MAX)
            return;
        int lo = 0, hi = aidx_n;
        while (lo < hi)
        {
            int m = (lo + hi) / 2;
            if (aidx[m].key < key) lo = m + 1; else hi = m;
        }
        rb->memmove(&aidx[lo + 1], &aidx[lo], (aidx_n - lo) * sizeof(aidx[0]));
        aidx_n++;
        i = lo;
    }
    aidx[i] = (struct idxent){ key, v, sig };
}

static void idx_drop(uint32_t key)
{
    int i = idx_find(key);
    if (i < 0)
        return;
    aidx_n--;
    rb->memmove(&aidx[i], &aidx[i + 1], (aidx_n - i) * sizeof(aidx[0]));
}

bool art_known_none(uint32_t key)
{
    int i = idx_find(key);
    return i >= 0 && !(aidx[i].v & 1);
}

static void art_close(void)
{
    if (art_fd_idx >= 0) rb->close(art_fd_idx);
    if (art_fd_big >= 0) rb->close(art_fd_big);
    if (art_fd_th >= 0) rb->close(art_fd_th);
    art_fd_idx = art_fd_big = art_fd_th = -1;
}

/* the index in RAM; a slot past the end of either data file was never
   completed and is dropped. Another layout starts the cache over. */
static void art_open(void)
{
    struct idxhdr h;
    rb->mkdir(ART_DIR);
    art_fd_idx = rb->open(ART_IDX, O_RDWR);
    art_fd_big = rb->open(ART_BIG, O_RDWR);
    art_fd_th = rb->open(ART_THUMB, O_RDWR);
    if (art_fd_idx < 0 || art_fd_big < 0 || art_fd_th < 0
        || rb->read(art_fd_idx, &h, sizeof(h)) != sizeof(h)
        || h.magic != ART_MAGIC || h.version != ART_VERSION
        || h.big != ART_S || h.thumb != THUMB_S)
    {
        art_close();
        rb->remove(ART_HIDX);   /* the full-size covers go with the cache */
        art_fd_idx = rb->open(ART_IDX, O_RDWR | O_CREAT | O_TRUNC, 0666);
        art_fd_big = rb->open(ART_BIG, O_RDWR | O_CREAT | O_TRUNC, 0666);
        art_fd_th = rb->open(ART_THUMB, O_RDWR | O_CREAT | O_TRUNC, 0666);
        h.magic = ART_MAGIC;
        h.version = ART_VERSION;
        h.big = ART_S;
        h.thumb = THUMB_S;
        if (art_fd_idx < 0 || art_fd_big < 0 || art_fd_th < 0
            || rb->write(art_fd_idx, &h, sizeof(h)) != sizeof(h))
            art_close();    /* no cache: covers are decoded on every visit */
        return;
    }
    int nb = rb->lseek(art_fd_big, 0, SEEK_END) / (int)(ART_PX * sizeof(fb_data));
    int nt = rb->lseek(art_fd_th, 0, SEEK_END) / (int)(THUMB_PX * sizeof(fb_data));
    int done = MIN(nb, nt), nread = 0;
    bool stale = false;
    /* who wrote a slot last owns its pixels; an unclean stop once let
       the index outlive short data files, slots were dealt again, and
       the old entries came back later pointing at other keys' covers
       (covers swapped at random between sessions). The loader is not
       up yet: its scratch holds slot -> last key. */
    uint32_t *owner = (uint32_t *)(void *)art_scratch;
    int nown = MIN(done, (int)(ART_SCRATCH / sizeof(*owner)));
    rb->memset(owner, 0, nown * sizeof(*owner));
    struct idxent e;
    while (rb->read(art_fd_idx, &e, sizeof(e)) == sizeof(e))
    {
        nread++;
        int slot = IDX_SLOT(e.v);
        if (!(e.v & 1))
        {
            /* no cover: with what that was read off (none_sig), it
               stands until the loader finds that changed; without, it
               was a cover's end and is looked for again */
            if (e.sig)
                idx_set(e.key, 0, e.sig);
            else
            {
                idx_drop(e.key);
                stale = true;
            }
        }
        else if (slot < nown)
        {
            art_slots = MAX(art_slots, slot + 1);
            idx_set(e.key, e.v & ~IDX_CHECKED, e.sig);
            owner[slot] = e.key;
        }
        else
            stale = true;
    }
    for (int i = 0; i < aidx_n; i++)
        ast.kept += !(aidx[i].v & 1);
    for (int i = aidx_n - 1; i >= 0; i--)
        if ((aidx[i].v & 1) && owner[IDX_SLOT(aidx[i].v)] != aidx[i].key)
        {
            aidx_n--;
            rb->memmove(&aidx[i], &aidx[i + 1], (aidx_n - i) * sizeof(aidx[0]));
            stale = true;
        }
    if (stale)
    {
        /* the file as RAM has it: what was dropped cannot come back */
        rb->lseek(art_fd_idx, sizeof(h), SEEK_SET);
        for (int i = 0; i < aidx_n; i++)
        {
            e = (struct idxent){ aidx[i].key, aidx[i].v & ~IDX_CHECKED, aidx[i].sig };
            rb->write(art_fd_idx, &e, sizeof(e));
        }
        rb->ftruncate(art_fd_idx, sizeof(h) + aidx_n * sizeof(e));
        rb->fsync(art_fd_idx);
    }
    else    /* appends go after the last whole entry */
        rb->lseek(art_fd_idx, sizeof(h) + nread * sizeof(e), SEEK_SET);
}

/* key's entry set, and written to the cache when save; synced so the
   entry is on disk only after the pixels it points at */
static void idx_put(uint32_t key, uint32_t v, uint32_t sig, bool save)
{
    idx_set(key, v, sig);
    if (save && art_fd_idx >= 0)
    {
        struct idxent e = { key, v & ~IDX_CHECKED, sig };
        rb->write(art_fd_idx, &e, sizeof(e));
        rb->fsync(art_fd_idx);
    }
}

/* a track of the album, into art_path */
static bool art_track(int32_t seek)
{
    struct tagcache_search tcs;
    if (!rb->tagcache_search(&tcs, tag_filename))
        return false;
    rb->tagcache_search_add_filter(&tcs, tag_album, seek);
    bool ok = rb->tagcache_get_next(&tcs, art_path, sizeof(art_path));
    rb->tagcache_search_finish(&tcs);
    return ok;
}

static bool art_embeds(void)
{
    int type = art_id3.albumart.type & AA_CLEAR_FLAGS_MASK;
    return art_id3.has_embedded_albumart && (type == AA_TYPE_JPG || type == AA_TYPE_PNG);
}

/* an image file beside art_path the core's search passes over, PNG being
   left out of it for the WPS, which does not decode it: into art_img */
static bool art_png_file(void)
{
    static const char *const names[] = { "cover.png", "folder.png" };
    const char *sl = rb->strrchr(art_path, '/');
    if (!sl)
        return false;
    for (int i = 0; i < (int)ARRAYLEN(names); i++)
    {
        rb->snprintf(art_img, sizeof(art_img), "%.*s/%s", (int)(sl - art_path),
                     art_path, names[i]);
        if (rb->file_exists(art_img))
            return true;
    }
    return false;
}

/* the file is a PNG, whatever its name says */
static bool art_is_png(const char *path)
{
    unsigned char head[8];
    int fd = rb->open(path, O_RDONLY);
    if (fd < 0)
        return false;
    bool png = rb->read(fd, head, sizeof(head)) == sizeof(head) && png_signature(head);
    rb->close(fd);
    return png;
}

/* the first file beside art_path that embeds a cover, into art_path and
   art_id3. Three files with a picture the decoder does not take (BMP or
   unknown) end the search: the rest of the show has the same, and reading
   a file's tags goes through the whole picture, over a megabyte each. */
#define EMB_SCAN 64
#define EMB_OTHER 3
static bool art_first_embedded(void)
{
    char *sl = rb->strrchr(art_path, '/');
    if (!sl)
        return false;
    *sl = '\0';
    DIR *dir = rb->opendir(art_path[0] ? art_path : "/");
    *sl = '/';
    if (!dir)
        return false;
    size_t dl = sl + 1 - art_path;
    bool ok = false;
    int other = 0;
    struct dirent *de;
    for (int n = 0; !ok && other < EMB_OTHER && n < EMB_SCAN && (de = rb->readdir(dir)); n++)
    {
        if (de->d_name[0] == '.' || (rb->dir_get_info(dir, de).attribute & ATTR_DIRECTORY))
            continue;
        rb->strlcpy(art_path + dl, (const char *)de->d_name, sizeof(art_path) - dl);
        bool read = rb->get_metadata(&art_id3, -1, art_path);
        ast.probed++;
        ok = read && art_embeds();
        other += read && !ok && art_id3.has_embedded_albumart;
    }
    rb->closedir(dir);
    return ok;
}

/* the source art_decode came to first, 0: none. A cover replaced has
   another size, nearly always: the file's for an image, the picture's for
   one embedded. An embedded picture's size is all of its signature: any
   track of the album gives the same one, where the track's path in it had
   a cover checked from another track (the one playing, not the list's)
   decoded again, and dropped at full size, once a session.
   art_sig_was: that older signature, still in the cache's index; equal,
   the source is the same and the entry is rewritten. */
static uint32_t art_sig, art_sig_was;
/* art_decode's false is an answer: it looked and there is no cover. Not
   so when it could not look (the file's tags unread) or when a picture
   it found would not decode. */
static bool art_none;

static uint32_t src_sig(const char *path, uint32_t a, uint32_t b)
{
    uint32_t h = name_key(path) ^ a * 2654435761u ^ b * 40503u;
    return h ? h : 1;
}

/* what "no cover" was read off, as a number: an episode's own file, or
   all that its show's folder holds, names and sizes. While that stays,
   the answer stands and is not looked for again: a show whose episodes
   carry a PNG picture had its 23 files read for one every session, 25 s
   of the loader in which no other cover came (on device). 0: not kept,
   as for an album, whose lookup is one file's. */
/* the decoders' version, in every "no cover" answer: one given before
   they took a format (PNG) is not taken as standing */
#define NONE_SALT 0x504e4701u
static uint32_t none_sig(const char *path, int how)
{
    if (how == AH_EPISODE)
    {
        int fd = rb->open(path, O_RDONLY);
        if (fd < 0)
            return 0;
        uint32_t size = (uint32_t)rb->ffilesize(fd);
        rb->close(fd);
        return src_sig(path, size, 1) ^ NONE_SALT;
    }
    if (how != AH_SHOW)
        return 0;
    static char dir[MAX_PATH];
    rb->strlcpy(dir, path, sizeof(dir));
    char *sl = rb->strrchr(dir, '/');
    if (!sl)
        return 0;
    *sl = '\0';
    DIR *d = rb->opendir(dir[0] ? dir : "/");
    if (!d)
        return 0;
    uint32_t h = 2166136261u;
    struct dirent *de;
    while ((de = rb->readdir(d)))
    {
        for (const char *s = (const char *)de->d_name; *s; s++)
            h = (h ^ (unsigned char)*s) * 16777619u;
        h = (h ^ (uint32_t)rb->dir_get_info(d, de).size) * 16777619u;
    }
    rb->closedir(d);
    h ^= NONE_SALT;
    return h ? h : 1;
}

/* the cover of art_path, scaled to fit an s px square and centred on the
   surface colour in dst; without dst, only where it is, in art_sig.
   AH_SETTING: embedded or in a file, in the order the album art setting
   prefers, files only when it is off (as PictureFlow does); AH_SHOW and
   AH_EPISODE: see their enum */
static bool art_decode(int s, fb_data *dst, int how)
{
    art_sig = art_sig_was = 0;
    art_none = false;
    if (!rb->get_metadata(&art_id3, -1, art_path))
        return false;
    int pref = how == AH_SHOW ? AA_PREFER_IMAGE_FILE
             : how == AH_EPISODE ? AA_PREFER_EMBEDDED : rb->global_settings->album_art;
    bool emb = art_embeds();
    const int fmt = FORMAT_NATIVE | FORMAT_RESIZE | FORMAT_KEEP_ASPECT;
    struct bitmap bm;
    int ret = -1;
    for (int pass = 0; pass < 3 && ret <= 0; pass++)
    {
        bm.width = bm.height = s;
        bm.data = (unsigned char *)art_scratch;
        /* a show without an image file: the first file of its folder
           that embeds one, whichever episode asks. The cache holds one
           cover a show, and the asking episode's own had it found
           changed, and decoded anew, each time another episode asked:
           an Ogg picture's size is its span in the file, page headers
           and all, bytes apart between files that carry the same one.
           Loose in /Podcasts or /Audiobooks, the files beside are other
           shows and books: the file's own. */
        if (pass == 2 && how == AH_SHOW && !loose_file(art_path))
        {
            static char asked[MAX_PATH];
            rb->strlcpy(asked, art_path, sizeof(asked));
            if (art_first_embedded())
                emb = true;
            else
            {
                /* none within reach: the asking file's, if it has one */
                rb->strlcpy(art_path, asked, sizeof(art_path));
                emb = emb && rb->get_metadata(&art_id3, -1, art_path) && art_embeds();
            }
        }
        if (pass != 1)
        {
            /* embedded: first when preferred, last when files are */
            if (!emb || pref != (pass == 0 ? AA_PREFER_EMBEDDED : AA_PREFER_IMAGE_FILE))
                continue;
            if (!art_sig)
            {
                art_sig = src_sig("", art_id3.albumart.size, 0);
                art_sig_was = src_sig(art_path, art_id3.albumart.pos,
                                      art_id3.albumart.size);
            }
            if (!dst)
                return true;
            int fd = rb->open(art_path, O_RDONLY);
            if (fd < 0)
                continue;
            rb->lseek(fd, art_id3.albumart.pos, SEEK_SET);
            if ((art_id3.albumart.type & AA_CLEAR_FLAGS_MASK) == AA_TYPE_PNG)
                ret = clip_png_fd(fd, art_id3.albumart.type, art_id3.albumart.size,
                                  &bm, ART_SCRATCH, C_SURFACE);
            else
                ret = rb->clip_jpeg_fd(fd, art_id3.albumart.type, art_id3.albumart.size,
                                       &bm, ART_SCRATCH, fmt, NULL);
            rb->close(fd);
        }
        else if (how != AH_EPISODE
                 && (rb->search_albumart_files(&art_id3, ":", art_img, sizeof(art_img))
                     || art_png_file()))
        {
            if (!art_sig)
            {
                int fd = rb->open(art_img, O_RDONLY);
                art_sig = src_sig(art_img, fd >= 0 ? (uint32_t)rb->ffilesize(fd) : 0, 0);
                if (fd >= 0)
                    rb->close(fd);
            }
            if (!dst)
                return true;
            const char *ext = rb->strrchr(art_img, '.');
            if (ext && !rb->strcasecmp(ext, ".bmp"))
                ret = rb->read_bmp_file(art_img, &bm, ART_SCRATCH, fmt, NULL);
            else if (art_is_png(art_img))
                ret = read_png_file(art_img, &bm, ART_SCRATCH, C_SURFACE);
            else
                ret = rb->read_jpeg_file(art_img, &bm, ART_SCRATCH, fmt, NULL);
        }
    }
    if (!dst || ret <= 0 || bm.width <= 0 || bm.height <= 0)
    {
        art_none = !art_sig;    /* every place looked in, no picture */
        return false;
    }
    int w = MIN(bm.width, s), h = MIN(bm.height, s);
    int ox = (s - w) / 2, oy = (s - h) / 2;
    const fb_data *src = (const fb_data *)(void *)art_scratch;
    for (int i = 0; i < s * s; i++)
        dst[i] = C_SURFACE;
    for (int y = 0; y < h; y++)
        rb->memcpy(dst + (oy + y) * s + ox, src + y * bm.width, w * sizeof(fb_data));
    return true;
}

/* box filter, an ss square down to a ds square */
static void box_scale(const fb_data *src, int ss, fb_data *dst, int ds)
{
    for (int ty = 0; ty < ds; ty++)
    {
        int y0 = ty * ss / ds, y1 = (ty + 1) * ss / ds;
        for (int tx = 0; tx < ds; tx++)
        {
            int x0 = tx * ss / ds, x1 = (tx + 1) * ss / ds;
            unsigned r = 0, g = 0, b = 0, n = (y1 - y0) * (x1 - x0);
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++)
                {
                    unsigned c = src[y * ss + x];
                    r += c >> 11;
                    g += (c >> 5) & 63;
                    b += c & 31;
                }
            dst[ty * ds + tx] = (fb_data)((r / n) << 11 | (g / n) << 5 | (b / n));
        }
    }
}

static int slot_of(const struct artslot *s, int n, uint32_t key)
{
    for (int i = 0; i < n; i++)
        if (s[i].key == key)
            return i;
    return -1;
}

/* the least recently drawn slot, never one drawn in the last frame nor one
   a pending want asks for */
static int slot_victim(struct artslot *s, int n, const struct artwant *keep, int nkeep)
{
    int best = -1;
    for (int i = 0; i < n; i++)
    {
        if (s[i].key && s[i].used + 1 >= art_frame)
            continue;
        if (s == bigs && s[i].key && s[i].key == art_pin)
            continue;
        bool kept = false;
        for (int j = 0; j < nkeep && !kept; j++)
            kept = s[i].key && keep[j].key == s[i].key;
        if (kept)
            continue;
        if (!s[i].key)
            return i;
        if (best < 0 || s[i].used < s[best].used)
            best = i;
    }
    return best;
}

/* how long the screen waited for a cover it asked for, for the journal:
   from the frame that first drew its empty square to its arrival, while
   every frame between went on asking. One in the cache is a read and
   should come at once; one to decode waits for a still screen first.
   The loader does one job at a time: the longest that ended with a
   cover still waited for is named. */
#define AW_N 8
static struct { uint32_t key; unsigned long t0, frame; bool cached; } aw[AW_N];
unsigned long aw_max[2];        /* to decode, in the cache */
static unsigned long aw_job_max;
int aw_late;            /* cached ones that took half a second and more */
static long aw_max_up;  /* the uptime, in s, of the longest of those */
const char *art_what = "";       /* the loader's job under way */
static const char *aw_job = "none";

static bool aw_live(int i)
{
    return aw[i].key && aw[i].frame + 1 >= art_frame;
}

static void aw_ask(uint32_t key)
{
    int spare = -1;
    for (int i = 0; i < AW_N; i++)
    {
        if (aw[i].key == key && aw_live(i))
        {
            aw[i].frame = art_frame;
            return;
        }
        if (!aw_live(i))
            spare = i;
    }
    if (spare < 0)
        return;
    aw[spare].key = key;
    aw[spare].t0 = NOW_US();
    aw[spare].frame = art_frame;
    aw[spare].cached = idx_find(key) >= 0;
}

static void aw_got(uint32_t key)
{
    for (int i = 0; i < AW_N; i++)
    {
        if (aw[i].key != key)
            continue;
        if (aw_live(i))
        {
            unsigned long dt = NOW_US() - aw[i].t0;
            if (aw[i].cached && dt > aw_max[1])
                aw_max_up = *rb->current_tick / HZ;
            aw_max[aw[i].cached] = MAX(aw_max[aw[i].cached], dt);
            aw_late += aw[i].cached && dt >= 500000ul;
        }
        aw[i].key = 0;
    }
}

static bool aw_waiting(void)
{
    for (int i = 0; i < AW_N; i++)
        if (aw_live(i))
            return true;
    return false;
}

static bool art_on_screen(uint32_t key)
{
    for (int j = 0; j < n_want_big; j++)
        if (want_big[j].key == key)
            return true;
    for (int j = 0; j < n_want_th; j++)
        if (want_th[j].key == key)
            return true;
    return hero_wanted && want_hero.key == key;
}

/* a fresh cover is not yet "drawn": the LRU may let it go before what
   the screen shows, and the wants keep the ones the screen asks for. Only
   one the screen waits for fades in: a prefetched one changes nothing. */
static void art_publish(struct artslot *s, uint32_t key)
{
    s->key = key;
    s->t = NOW_US();
    s->used = art_frame - 2;
    if (art_on_screen(key))
        art_arrival = s->t;
    if (s != &hero)
        aw_got(key);
}

/* art_tmp and thumb_tmp into the cache's slot, on the disk before the
   index entry that will point at them */
static bool art_store(int slot)
{
    int bb = ART_PX * sizeof(fb_data), tb = THUMB_PX * sizeof(fb_data);
    return rb->lseek(art_fd_big, (off_t)slot * bb, SEEK_SET) >= 0
           && rb->write(art_fd_big, art_tmp, bb) == bb
           && rb->lseek(art_fd_th, (off_t)slot * tb, SEEK_SET) >= 0
           && rb->write(art_fd_th, thumb_tmp, tb) == tb
           && rb->fsync(art_fd_big) >= 0
           && rb->fsync(art_fd_th) >= 0;
}

/* one cover into RAM: read back from the disk cache, or decoded (and then
   added to the cache). Nothing here yields between choosing a slot and
   filling it but the disk read, and the slot is marked empty during it.
   False when there was nothing to do: no slot could be freed. */
static bool art_load(uint32_t key, int32_t seek, const char *path, int how, bool big)
{
    int i = idx_find(key);
    if (i >= 0)
    {
        struct artslot *s = big ? bigs : thumbs;
        int n = big ? BIG_SLOTS : THUMB_SLOTS;
        int v = big ? slot_victim(s, n, want_big, n_want_big)
                    : slot_victim(s, n, want_th, n_want_th);
        if (v < 0)
            return false;
        int px = big ? ART_PX : THUMB_PX;
        fb_data *dst = (big ? big_px : thumb_px) + v * px;
        int fd = big ? art_fd_big : art_fd_th;
        s[v].key = 0;
        unsigned long t0 = NOW_US();
        int bytes = px * sizeof(fb_data);
        art_urgent(true);
        bool ok = fd >= 0 && rb->lseek(fd, (off_t)IDX_SLOT(aidx[i].v) * bytes, SEEK_SET) >= 0
                  && rb->read(fd, dst, bytes) == bytes;
        art_urgent(false);
        unsigned long dt = NOW_US() - t0;
        ast.rd++;
        ast.rd_sum += dt;
        ast.rd_max = MAX(ast.rd_max, dt);
        if (ok)
            art_publish(&s[v], key);
        else
            aidx[i].v = IDX_CHECKED;    /* unreadable: no cover for this session */
        return true;
    }

    if (path && path[0])
        rb->strlcpy(art_path, path, sizeof(art_path));
    unsigned long t0 = NOW_US();
    static bool dec_up;
    boost(&dec_up, true);       /* a cover comes in four times sooner */
    art_decoding = true;
    bool ok = ((path && path[0]) || art_track(seek)) && art_decode(ART_S, art_tmp, how);
    art_decoding = false;
    boost(&dec_up, false);
    unsigned long dt = NOW_US() - t0;
    if (!ok)
    {
        ast.none++;
        ast.none_max = MAX(ast.none_max, dt);
        /* none, kept with what that was read off when the lookup was an
           answer; else looked for again next session */
        uint32_t ns = art_none && path && path[0] ? none_sig(path, how) : 0;
        idx_put(key, IDX_CHECKED, ns, ns != 0);
        return true;
    }
    ast.dec++;
    ast.dec_sum += dt;
    ast.dec_max = MAX(ast.dec_max, dt);

    box_scale(art_tmp, ART_S, thumb_tmp, THUMB_S);
    int v = slot_victim(thumbs, THUMB_SLOTS, want_th, n_want_th);
    if (v >= 0)
    {
        rb->memcpy(thumb_px + v * THUMB_PX, thumb_tmp, THUMB_PX * sizeof(fb_data));
        art_publish(&thumbs[v], key);
    }
    bool wanted = big;
    for (int j = 0; j < n_want_big; j++)
        wanted |= want_big[j].key == key;
    v = wanted ? slot_victim(bigs, BIG_SLOTS, want_big, n_want_big) : -1;
    if (v >= 0)
    {
        rb->memcpy(big_px + v * ART_PX, art_tmp, ART_PX * sizeof(fb_data));
        art_publish(&bigs[v], key);
    }

    /* into the cache: the data first, the index entry that points at it
       last, so an interrupted write leaves no entry behind */
    if (art_fd_idx < 0 || aidx_n >= IDX_MAX || !art_store(art_slots))
        return true;
    idx_put(key, (uint32_t)art_slots++ << 1 | 1 | IDX_CHECKED, art_sig, true);
    return true;
}

/* the decoder gives the CPU back only once a row of blocks is done, tens
   of ms into a large JPEG: while the screen moves, covers are only read
   back from the cache, and decoding waits until it has been still a while */
#define T_ART_HOLD  200     /* ms */
unsigned long ui_move_us;
unsigned long ui_input_us;       /* the last press or wheel notch */
static bool art_deferred;

/* the full-size cache's index in RAM. Its files are opened for each read
   and write: the core's open files are few, and playback's come first. */
static void hx_open(void)
{
    struct hxhdr h;
    int bytes = HERO_PX * sizeof(fb_data);
    hx_n = 0;
    hx_done = 0;
    int fd = rb->open(ART_HIDX, O_RDONLY);
    if (fd >= 0)
    {
        if (rb->read(fd, &h, sizeof(h)) == sizeof(h)
            && h.magic == HX_MAGIC && h.size == HERO_S)
        {
            int n = rb->read(fd, hx, HERO_SLOTS * sizeof(hx[0]));
            hx_n = MAX(n, 0) / (int)sizeof(hx[0]);
            hx_done = h.done;
        }
        rb->close(fd);
    }
    /* an entry is written after its pixels: one past the data's end
       names nothing */
    fd = rb->open(ART_HBIG, O_RDONLY);
    if (fd >= 0)
    {
        hx_n = MIN(hx_n, (int)(rb->lseek(fd, 0, SEEK_END) / bytes));
        rb->close(fd);
    }
    else
        hx_n = 0;
    if (!hx_n)      /* the one-cover file this cache replaces */
        rb->remove(ART_DIR "/hero.dat");
}

static int hx_find(uint32_t key)
{
    for (int i = 0; i < hx_n; i++)
        if (hx[i] == key)
            return i;
    return -1;
}

static bool hx_read(int slot, fb_data *dst)
{
    int bytes = HERO_PX * sizeof(fb_data);
    unsigned long t0 = NOW_US();
    int fd = rb->open(ART_HBIG, O_RDONLY);
    bool ok = fd >= 0 && rb->lseek(fd, (off_t)slot * bytes, SEEK_SET) >= 0
              && rb->read(fd, dst, bytes) == bytes;
    if (fd >= 0)
        rb->close(fd);
    hst.rd++;
    hst.rd_max = MAX(hst.rd_max, NOW_US() - t0);
    return ok;
}

/* the index's header, with what the filling has been through */
static bool hx_head(int fi)
{
    struct hxhdr h = { HX_MAGIC, HERO_S, hx_done };
    return rb->lseek(fi, 0, SEEK_SET) >= 0 && rb->write(fi, &h, sizeof(h)) == sizeof(h);
}

/* slot's key, in RAM and in the open index */
static bool hx_name(int fi, int slot, uint32_t key)
{
    hx[slot] = key;
    return rb->lseek(fi, sizeof(struct hxhdr) + (off_t)slot * sizeof(key), SEEK_SET) >= 0
           && rb->write(fi, &key, sizeof(key)) == sizeof(key) && rb->fsync(fi) >= 0;
}

/* key's cover is another now: its slot is free */
static void hx_drop(uint32_t key)
{
    int slot = hx_find(key);
    if (slot < 0)
        return;
    int fi = rb->open(ART_HIDX, O_RDWR);
    if (fi >= 0)
    {
        hx_name(fi, slot, 0);
        rb->close(fi);
    }
    hx[slot] = 0;
}

/* px into the cache as key's: over its old slot or a free one, else after
   the last, else, the cache full, over any. The pixels are on the disk
   before the key that names them, and a slot changing hands is named by
   none meanwhile. */
static bool hx_store(uint32_t key, const fb_data *px)
{
    int bytes = HERO_PX * sizeof(fb_data);
    unsigned long t0 = NOW_US();
    int slot = hx_find(key);
    if (slot < 0)
        slot = hx_find(0);
    if (slot < 0)
        slot = hx_n < HERO_SLOTS ? hx_n : rb->rand() % HERO_SLOTS;
    /* empty: whatever the files held is another layout's */
    int fl = O_RDWR | O_CREAT | (hx_n ? 0 : O_TRUNC);
    int fi = rb->open(ART_HIDX, fl, 0666);
    int fd = rb->open(ART_HBIG, fl, 0666);
    bool ok = fi >= 0 && fd >= 0 && (hx_n || hx_head(fi))
              && (slot == hx_n || hx_name(fi, slot, 0))
              && rb->lseek(fd, (off_t)slot * bytes, SEEK_SET) >= 0
              && rb->write(fd, px, bytes) == bytes && rb->fsync(fd) >= 0
              && hx_name(fi, slot, key);
    if (fi >= 0)
        rb->close(fi);
    if (fd >= 0)
        rb->close(fd);
    if (ok)
    {
        hx_n = MAX(hx_n, slot + 1);
        hst.st++;
        hst.st_max = MAX(hst.st_max, NOW_US() - t0);
    }
    else
    {
        if (slot < hx_n)
            hx[slot] = 0;
        hst.st_bad++;
    }
    return ok;
}

/* home's cover at full size: read back from its cache, else, with decode,
   decoded and added to it. False when there was nothing to do: not in the
   cache and no decode, or the screen moves and decoding waits, unless
   moving says it must not */
static bool hero_load(const struct artwant *asked, bool decode, bool moving)
{
    /* its own copy, as art_check's: the cover is named, and written to
       the cache, by the key the load began with */
    static struct artwant own;
    own = *asked;
    const struct artwant *w = &own;
    int slot = hx_find(w->key);
    if (slot >= 0)
    {
        hero.key = 0;
        art_urgent(true);
        bool got = hx_read(slot, hero_px);
        art_urgent(false);
        if (got)
        {
            art_publish(&hero, w->key);
            return true;
        }
        hx[slot] = 0;           /* unreadable: decoded again, into a free slot */
    }
    if (!decode)
        return false;
    if (!moving && NOW_US() - ui_move_us < T_ART_HOLD * 1000ul)
    {
        art_deferred = true;
        return false;
    }
    hero.key = 0;
    if (w->path[0])
        rb->strlcpy(art_path, w->path, sizeof(art_path));
    static bool dec_up;
    unsigned long t0 = NOW_US();
    boost(&dec_up, true);
    art_decoding = true;
    bool ok = (w->path[0] || art_track(w->seek)) && art_decode(HERO_S, hero_px, w->how);
    art_decoding = false;
    boost(&dec_up, false);
    if (!ok)
    {
        hero_none = w->key;
        return true;
    }
    hst.dec++;
    hst.dec_max = MAX(hst.dec_max, NOW_US() - t0);
    /* on screen before it is written: the disk is the playback's just
       after a launch */
    art_publish(&hero, w->key);
    hx_store(w->key, hero_px);
    return true;
}

/* the playing track's full-size cover decoded as the track starts, not
   when home first shows it (blurry upscale meanwhile). One request a
   track, served after everything the screen asks: the draw-side version
   re-asked every frame and starved the lists (see the backlog). It does
   not wait for a still screen: the way back to home after a launch is
   all moves, and the cover has to be there on arrival. */
static struct artwant hero_pre;
static uint32_t hero_pre_show;  /* an episode's show: its cover, the episode having none */
static bool hero_pre_want;      /* set by the UI, cleared by the loader */

/* the Music grid's tile pool (loaded below, drawn by home) */
fb_data *hgp_px;
unsigned char hgp_state[HGP_SLOTS];
static uint32_t hgp_key[HGP_SLOTS];
int32_t hgp_seek[HGP_SLOTS];
int32_t hg_bag[2][HG_BAG];       /* one serves while one refills */
int hg_bag_a;                    /* the serving bag */
int hg_bag_n, hg_bag_used;
bool hg_bag_want;
static int hg_walks, hg_albums;         /* sample walks; the library's albums */
unsigned hgp_gen;        /* bumped on arrival: the screen redraws */
/* the grid's boot file: last session's tiles, raw, read before the
   database is even up; the grid starts full and the database's draws
   replace it tile by tile */
#define ART_GRID    ART_DIR "/grid.dat"
struct gridhdr { uint32_t magic, size, n; };
int hg_boot_n;           /* tiles read into pool slots 0.. */
int hg_boot_used;        /* how many the cells adopted */
static bool hg_boot_tried;
bool hg_save_want;
int hg_saved_n;
static int hg_saves;        /* the last save's tiles; how often */
int hg_swept;                    /* orphan slots reclaimed */
/* each cell's pool slot: -1 waits for one; an album without art is let
   go and the next of the bag is asked, so no tile stays a bare color */
signed char hg_slot[HG_N];

/* the panels' boot file: the Podcasts and Audiobooks panels as last
   committed, read back at start so neither sits empty while the
   database comes up (behind the RAM copy, up to a minute) and the
   walks run. The walks correct it; a library changed over USB shows
   last session's panel only until then. The covers themselves come
   from the 140 px cache by the snapshot's keys, so they are up at
   once too. */
#define ART_PANELS  ART_DIR "/panels.dat"
struct panelsnap {
    uint32_t magic, size;
    struct podpanel p;
    struct bookpanel b;
};
static struct panelsnap pp_snap;    /* what the loader writes out */
static unsigned pp_gen;             /* UI bumps; the loader copies stable */
static bool pp_save_want;
static int pp_boot;                 /* 1: restored; journal */
bool pod_known, bk_known;    /* restored or walked: empty is empty */
int db_regens;   /* times a scan's changes had the lists redone */
bool db_updating;    /* an update scan runs: empty panels say so */
int db_checked;      /* its files so far */
/* General's Update Library was pressed, the scan count then: its end is
   told in a toast */
bool lib_asked;
int lib_scans;
int db_gen_seen;     /* the database's changes the lists took in */
static int pp_saves;

/* a walk committed: the panels differ from the file? write them back
   (from the loader thread, behind everything the screen asks) */
void pp_mark(void)
{
    if (pp_snap.magic
        && !rb->memcmp(&pp_snap.p, &pod, sizeof(pod))
        && !rb->memcmp(&pp_snap.b, &bk, sizeof(bk)))
        return;
    pp_snap.magic = ART_MAGIC;
    pp_snap.size = sizeof(pp_snap);
    pp_snap.p = pod;
    pp_snap.b = bk;
    pp_gen++;
    pp_save_want = true;
}

/* at start, once, on the UI thread: one short read */
void panels_restore(void)
{
    int fd = rb->open(ART_PANELS, O_RDONLY);
    if (fd < 0)
        return;
    if (rb->read(fd, &pp_snap, sizeof(pp_snap)) == (ssize_t)sizeof(pp_snap)
        && pp_snap.magic == ART_MAGIC && pp_snap.size == sizeof(pp_snap))
    {
        pod = pp_snap.p;
        bk = pp_snap.b;
        pp_boot = 1;
        pod_known = bk_known = true;
    }
    else
        rb->memset(&pp_snap, 0, sizeof(pp_snap));
    rb->close(fd);
}

/* the loader's turn: write the snapshot whole, never a torn one */
static bool pp_job(void)
{
    if (!pp_save_want)
        return false;
    unsigned g = pp_gen;
    struct panelsnap *s = (struct panelsnap *)(void *)art_scratch;
    rb->memcpy(s, &pp_snap, sizeof(*s));
    if (g != pp_gen)
        return true;        /* changed under the copy: next pass */
    pp_save_want = false;
    int fd = rb->open(ART_PANELS, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0)
    {
        if (rb->write(fd, s, sizeof(*s)) != (ssize_t)sizeof(*s))
            rb->remove(ART_PANELS);
        else
            pp_saves++;
        rb->close(fd);
    }
    return true;
}

static bool art_missing(const struct artslot *s, int n, uint32_t key)
{
    return key && slot_of(s, n, key) < 0 && !art_known_none(key);
}

/* key's cover gone from RAM, wherever it was */
static void art_forget(uint32_t key)
{
    for (int i = 0; i < THUMB_SLOTS; i++)
        if (thumbs[i].key == key)
            thumbs[i].key = 0;
    for (int i = 0; i < BIG_SLOTS; i++)
        if (bigs[i].key == key)
            bigs[i].key = 0;
    if (hero.key == key)
        hero.key = 0;
    if (hero_none == key)
        hero_none = 0;
    hx_drop(key);
    if (scaled_key == key)
        scaled_key = 0;
    for (int i = 0; i < HGP_SLOTS; i++)
        if (hgp_state[i] == HGP_OK && hgp_key[i] == key)
            hgp_state[i] = HGP_WANT;    /* its tile reloads from the new source */
}

/* a cover read back from the cache, once a session: where it comes from
   looked up again, not decoded. Another file or another size: decoded
   anew into its slot; none any more: the key has none. While the screen
   moves, this waits. False when there was nothing to do. */
static bool art_check(const struct artwant *asked)
{
    int i = idx_find(asked->key);
    if (i < 0 || (aidx[i].v & IDX_CHECKED))
        return false;
    /* its own copy: the wants are the screen's, set anew by every frame
       drawn during the disk's waits. Read again after them, this one
       was another cover's: the Podcasts panel's cover decoded anew, the
       wheel moved on to Audiobooks, and the book's index entry was
       written pointing at the podcast's slot (on device, kept on disk). */
    static struct artwant own;
    own = *asked;
    const struct artwant *w = &own;
    if (!(aidx[i].v & 1))
    {
        /* no cover, an earlier session's answer: a folder's listing or
           a file's size tells whether it stands. Changed, the key is
           forgotten and looked for as one never seen. */
        uint32_t ns = w->path[0] ? none_sig(w->path, w->how) : 0;
        i = idx_find(w->key);
        if (i < 0)
            return true;
        if (ns && ns == aidx[i].sig)
        {
            aidx[i].v |= IDX_CHECKED;
            ast.same++;
        }
        else
        {
            idx_drop(w->key);
            ast.redo++;
            art_arrival = NOW_US();     /* the screen asks again */
        }
        return true;
    }
    /* nothing presses: the screen still, and the wheel calm as for any
       decode. A source found changed is decoded anew here, a second or
       two the loader cannot leave for what the screen asks next. */
    if (NOW_US() - ui_move_us < T_ART_HOLD * 1000ul || NOW_US() - ui_input_us < HX_IDLE)
    {
        art_deferred = true;
        return false;
    }
    aidx[i].v |= IDX_CHECKED;
    uint32_t v = aidx[i].v, was = aidx[i].sig;
    if (w->path[0])
        rb->strlcpy(art_path, w->path, sizeof(art_path));
    else if (!art_track(w->seek))
        return true;        /* the album is gone from the database */
    static char from[MAX_PATH];
    rb->strlcpy(from, art_path, sizeof(from));
    static bool dec_up;
    boost(&dec_up, true);
    art_decoding = true;
    bool ok = art_decode(0, NULL, w->how);
    if (ok && (art_sig == was || (art_sig_was && art_sig_was == was)))
    {
        art_decoding = false;
        boost(&dec_up, false);
        if (art_sig != was)
            idx_put(w->key, v, art_sig, true);
        return true;
    }
    ast.again++;
    rb->strlcpy(art_path, from, sizeof(art_path));
    ok = ok && art_decode(ART_S, art_tmp, w->how);
    art_decoding = false;
    boost(&dec_up, false);
    art_forget(w->key);
    if (ok)
    {
        box_scale(art_tmp, ART_S, thumb_tmp, THUMB_S);
        ok = art_fd_idx >= 0 && art_store(IDX_SLOT(v));
    }
    if (ok)
        idx_put(w->key, v, art_sig, true);
    else
    {
        /* none any more: kept as such when that is an answer, else
           dropped from the file and looked for again next session */
        uint32_t ns = art_none && w->path[0] ? none_sig(w->path, w->how) : 0;
        idx_put(w->key, IDX_CHECKED, ns, art_fd_idx >= 0);
        art_arrival = NOW_US();     /* nothing comes in: the screen redraws for it */
    }
    return true;
}

/* ---------- the Music grid's covers ---------- */
/* The grid shows random albums. The UI thread fills a slot's seek and
   marks it wanted; this side turns the album's seek into its cover key
   and a track's path, loads the cover through the common cache (so the
   lists and the grid share entries), and leaves a 56 px tile in the pool.
   The bag holds the albums' seeks, sampled anew when it runs out. */
/* the loader's own result buffer: tcs_buf belongs to the UI thread's
   list builds, and a tagcache read can yield mid-walk */
static char hg_tcs[TAG_MAXLEN + 32];

/* the boot file read once, first of all the loader's work; later, the
   session's own grid written back for the next boot. The tiles go
   through art_scratch in one piece, so a cell changing hands mid-write
   cannot tear a tile. */
static bool hg_boot_job(void)
{
    if (!hg_boot_tried)
    {
        hg_boot_tried = true;
        struct gridhdr h;
        int fd = rb->open(ART_GRID, O_RDONLY);
        if (fd < 0)
            return false;
        int bytes = HGP_PX * sizeof(fb_data);
        if (rb->read(fd, &h, sizeof(h)) == sizeof(h)
            && h.magic == ART_MAGIC && h.size == HGP_S)
        {
            int n = MIN((int)h.n, HG_N);
            for (int s = 0; s < n; s++)
            {
                if (rb->read(fd, hgp_px + s * HGP_PX, bytes) != bytes)
                    break;
                hgp_key[s] = 0;
                hgp_state[s] = HGP_OK;
                hg_boot_n = s + 1;
            }
            hgp_gen++;
        }
        rb->close(fd);
        return true;
    }
    if (hg_save_want)
    {
        hg_save_want = false;
        fb_data *buf = (fb_data *)(void *)art_scratch;
        int n = 0;
        for (int k = 0; k < HG_N && n < HG_N; k++)
        {
            int s = hg_slot[k];
            if (s >= 0 && hgp_state[s] == HGP_OK)
                rb->memcpy(buf + n++ * HGP_PX, hgp_px + s * HGP_PX,
                           HGP_PX * sizeof(fb_data));
        }
        if (!n)
            return true;    /* nothing yet: last session's file stays */
        struct gridhdr h = { ART_MAGIC, HGP_S, (uint32_t)n };
        int fd = rb->open(ART_GRID, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd >= 0)
        {
            if (rb->write(fd, &h, sizeof(h)) != sizeof(h)
                || rb->write(fd, buf, n * HGP_PX * (int)sizeof(fb_data))
                   != n * HGP_PX * (int)sizeof(fb_data))
                h.n = 0;
            rb->close(fd);
            if (!h.n)
                rb->remove(ART_GRID);
            else
            {
                hg_saved_n = n;
                hg_saves++;
            }
        }
        return true;
    }
    return false;
}

/* every album's seek has the same chance of a bag slot; the spare bag
   fills while the other serves, and an empty walk (the database busy)
   leaves the serving one in place rather than starve the grid */
static void hg_fill_bag(void)
{
    struct tagcache_search tcs;
    int b = hg_bag_a ^ 1, n = 0, seen = 0;
    if (rb->tagcache_search(&tcs, tag_album))
    {
        while (rb->tagcache_get_next(&tcs, hg_tcs, sizeof(hg_tcs)))
        {
            seen++;
            if (n < HG_BAG)
                hg_bag[b][n++] = tcs.result_seek;
            else
            {
                int j = rb->rand() % seen;
                if (j < HG_BAG)
                    hg_bag[b][j] = tcs.result_seek;
            }
        }
        rb->tagcache_search_finish(&tcs);
    }
    if (n)
    {
        hg_bag_a = b;
        hg_bag_used = 0;
        hg_bag_n = n;
        hg_walks++;
        hg_albums = seen;
    }
    hg_bag_want = false;
}

/* the album's cover key, as the lists key it, and a track of it */
static uint32_t hg_resolve(int32_t seek)
{
    static char alb[TAG_MAXLEN], art[TAG_MAXLEN];
    struct tagcache_search tcs;
    if (!rb->tagcache_search(&tcs, tag_title))
        return 0;
    rb->tagcache_search_add_filter(&tcs, tag_album, seek);
    uint32_t key = 0;
    if (rb->tagcache_get_next(&tcs, hg_tcs, sizeof(hg_tcs))
        && rb->tagcache_retrieve(&tcs, tcs.idx_id, tag_filename,
                                 art_path, sizeof(art_path)))
    {
        if (!entry_tag(&tcs, tag_album, alb, sizeof(alb)))
            alb[0] = '\0';
        if (!entry_tag(&tcs, tag_albumartist, art, sizeof(art))
            && !entry_tag(&tcs, tag_artist, art, sizeof(art)))
            art[0] = '\0';
        key = album_key(alb, art);
        if (!key)       /* untagged: its folder's, as track_key does */
        {
            char *sl = rb->strrchr(art_path, '/');
            if (sl)
            {
                *sl = '\0';
                key = name_key(art_path) ^ 0x80000000u;
                *sl = '/';
            }
        }
    }
    rb->tagcache_search_finish(&tcs);
    return key;
}

static bool art_can(uint32_t key);

/* one wanted grid slot filled; false when none waits or the hold defers */
static bool hgp_job(void)
{
    if (hg_bag_want)
    {
        art_what = "the grid's album walk";
        hg_fill_bag();
        return true;
    }
    for (int s = 0; s < HGP_SLOTS; s++)
    {
        if (hgp_state[s] != HGP_WANT)
            continue;
        uint32_t key = hg_resolve(hgp_seek[s]);
        if (!key)
        {
            if (hgp_state[s] == HGP_WANT)   /* the cell may have let go */
                hgp_state[s] = HGP_NONE;
            hgp_gen++;
            return true;
        }
        if (!art_can(key))
            return false;
        int i = idx_find(key);
        if ((i < 0 || !(aidx[i].v & 1)) && !art_known_none(key))
        {
            /* through the common path: decoded once, cached for the
               lists too; art_path survives art_load as the want's path */
            art_load(key, hgp_seek[s], art_path, AH_SETTING, false);
            i = idx_find(key);
        }
        bool ok = false;
        if (i >= 0 && (aidx[i].v & 1) && art_fd_big >= 0)
        {
            int bytes = ART_PX * sizeof(fb_data);
            ok = rb->lseek(art_fd_big, (off_t)IDX_SLOT(aidx[i].v) * bytes,
                           SEEK_SET) >= 0
                 && rb->read(art_fd_big, art_tmp, bytes) == bytes;
            if (ok)
                box_scale(art_tmp, ART_S, hgp_px + s * HGP_PX, HGP_S);
        }
        /* a cell freed mid-load (its column left the screen) must not
           come back loaded and unheld: the slot stays free */
        if (hgp_state[s] == HGP_WANT)
        {
            hgp_key[s] = ok ? key : 0;
            hgp_state[s] = ok ? HGP_OK : HGP_NONE;
        }
        hgp_gen++;
        return true;
    }
    return false;
}

/* a cover in the cache is read back at any time; one to look for and
   decode waits for a still screen, and for a start from silence to have
   sounded: Now Playing asks for a new episode's own as the track is
   launched, seconds of disk against its first buffering */
static bool art_can(uint32_t key)
{
    if (idx_find(key) >= 0
        || (NOW_US() - ui_move_us >= T_ART_HOLD * 1000ul && !ui.art_hold))
        return true;
    art_deferred = true;
    return false;
}

/* ---------- the full-size covers, ahead of their playing ---------- */
/* The albums' seeks, walked once a session and again when the database
   changes; each album in turn has its cover decoded at full size into the
   cache, off screen. A walk gone through to the end is remembered by the
   seeks' hash in the cache's header, so a later session does not look
   every album up again. */
static int32_t hf_seek[HERO_SLOTS];
static int hf_n, hf_i, hf_gen;
static bool hf_walked, hf_off;
static uint32_t hf_hash;
static long hf_retry;
static uint32_t hf_failed[8];   /* keys that gave nothing this session */
static int hf_nfail;
static int hf_filled;           /* covers added by the filling, for the log */

/* key's cover into the full-size cache; its 140 px one first when the
   covers' cache has none. False when there is nothing to do for it. */
static bool hx_fill(uint32_t key, int32_t seek, const char *path, int how)
{
    if (!key || art_known_none(key))
        return false;
    for (int i = 0; i < (int)ARRAYLEN(hf_failed); i++)
        if (hf_failed[i] == key)
            return false;
    if (idx_find(key) < 0)
        return art_load(key, seek, path, how, false);
    /* its 140 px one looked at first, the full-size one there or not: a
       source that changed has both decoded anew now, rather than the
       full-size one dropped as it comes on screen */
    static struct artwant w;    /* the loader's stack is small */
    want_set(&w, key, seek, path, how);
    if (art_check(&w))
        return true;
    if (hx_find(key) >= 0)
        return false;
    rb->strlcpy(art_path, w.path, sizeof(art_path));
    static bool dec_up;
    unsigned long t0 = NOW_US();
    boost(&dec_up, true);
    art_decoding = true;
    bool ok = art_decode(HERO_S, hero_tmp, how);
    art_decoding = false;
    boost(&dec_up, false);
    if (ok)
    {
        hst.dec++;
        hst.dec_max = MAX(hst.dec_max, NOW_US() - t0);
        /* a cache that cannot be written is not decoded for again */
        if (hx_store(key, hero_tmp))
            hf_filled++;
        else
            hf_off = true;
    }
    else
        hf_failed[hf_nfail++ % ARRAYLEN(hf_failed)] = key;
    return true;
}

/* one cover more in the full-size cache, while nothing is pressed and no
   panel's walk waits for a quiet disk. First what home's panels would
   start, the episode and the book they show; then the albums. */
static bool hx_fill_job(void)
{
    static char path[MAX_PATH];
    if (hf_off || NOW_US() - ui_input_us < HX_IDLE || sw_busy())
        return false;
    if (pod.path[0])
    {
        uint32_t show = pod.key, ep = ep_key(pod.path);
        rb->strlcpy(path, pod.path, sizeof(path));
        if (hx_fill(ep, -1, path, AH_EPISODE)
            || (art_known_none(ep) && hx_fill(show, -1, path, AH_SHOW)))
            return true;
    }
    if (bk.path[0])
    {
        uint32_t key = bk.key;
        rb->strlcpy(path, bk.path, sizeof(path));
        if (hx_fill(key, -1, path, AH_SHOW))
            return true;
    }
    /* the albums only into free slots: full, the filling would turn the
       cache over for ever */
    struct tagcache_stat *st = rb->tagcache_get_stat();
    if (!st || !st->ready || hx_n >= HERO_SLOTS)
        return false;
    if (!hf_walked || hf_gen != st->generation)
    {
        if (TIME_BEFORE(*rb->current_tick, hf_retry))
            return false;
        hf_retry = *rb->current_tick + 30 * HZ;
        struct tagcache_search tcs;
        int n = 0;
        uint32_t h = 2166136261u;
        if (rb->tagcache_search(&tcs, tag_album))
        {
            while (n < HERO_SLOTS && rb->tagcache_get_next(&tcs, hg_tcs, sizeof(hg_tcs)))
            {
                hf_seek[n++] = tcs.result_seek;
                h = (h ^ (uint32_t)tcs.result_seek) * 16777619u;
            }
            rb->tagcache_search_finish(&tcs);
        }
        if (!n)
            return false;       /* the database busy: later */
        hf_n = n;
        hf_hash = h ? h : 1;
        hf_gen = st->generation;
        hf_walked = true;
        hf_i = hf_hash == hx_done ? n : 0;
        return true;
    }
    for (int looked = 0; hf_i < hf_n && looked < 16; looked++)
    {
        uint32_t key = hg_resolve(hf_seek[hf_i]);
        if (hx_fill(key, hf_seek[hf_i], art_path, AH_SETTING))
            return true;
        if (++hf_i == hf_n && !hf_off && hx_done != hf_hash)
        {
            hx_done = hf_hash;
            int fi = hx_n ? rb->open(ART_HIDX, O_RDWR) : -1;
            if (fi >= 0)
            {
                hx_head(fi);
                rb->close(fi);
            }
        }
    }
    return hf_i < hf_n;
}

/* the next piece of work, most urgent first: the covers on screen, the
   thumbnails on screen, then the album list around its selection, unless
   Now Playing hides it */

static bool art_job(void)
{
    art_deferred = false;
#ifndef SIMULATOR
    /* the drive woken for the loop (disk_up): its settle is this
       thread's wait, a sector read all it takes */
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
    if (launch_job())
        return true;
    /* the grid's boot file: one read, before anything else, so home's
       Music panel starts full; its write-back is idle work */
    art_what = "the grid's file";
    if (!hg_boot_tried && hg_boot_job())
        return true;
    /* home's full-size cover: straight from its file when it is there,
       decoded only once the cache's cover is up */
    bool hw = hero_wanted && want_hero.key != hero.key && want_hero.key != hero_none
              && !art_known_none(want_hero.key);
    art_what = "a full-size cover read";
    if (hw && hero_load(&want_hero, false, false))
        return true;
    art_what = "a cover";
    for (int i = 0; i < n_want_big; i++)
    {
        struct artwant w = want_big[i];
        if (art_missing(bigs, BIG_SLOTS, w.key) && art_can(w.key)
            && art_load(w.key, w.seek, w.path, w.how, true))
            return true;
    }
    art_what = "a full-size cover decoded";
    if (hw && hero_load(&want_hero, true, false))
        return true;
    art_what = "a thumbnail";
    for (int i = 0; i < n_want_th; i++)
    {
        struct artwant w = want_th[i];
        if (art_missing(thumbs, THUMB_SLOTS, w.key) && art_can(w.key)
            && art_load(w.key, w.seek, w.path, w.how, false))
            return true;
    }
    /* the Music grid's tiles: ahead of the once-a-session checks, so the
       grid fills while home idles, still behind what the screen shows */
    art_what = "the grid";
    if (hgp_job() || hg_boot_job() || pp_job())
        return true;
    /* the covers on screen that came from the cache: still what their
       files hold? */
    art_what = "a cover's source checked";
    for (int i = 0; i < n_want_big; i++)
        if (art_check(&want_big[i]))
            return true;
    for (int i = 0; i < n_want_th; i++)
        if (art_check(&want_th[i]))
            return true;
    if (hero_wanted && art_check(&want_hero))
        return true;
    /* the playing track's hero, once, behind everything else; a hero
       on view for another key keeps the one buffer to itself. A start
       from silence goes first: its decode stole the disk from the first
       buffering and the sound came 2-3 s late (DIAG snd on device) */
    art_what = "the playing track's cover";
    if (hero_pre_want && !ui.art_hold)
    {
        /* its own copy: the UI sets the next track's during the disk's
           waits, and the load must end on the key it began with */
        struct artwant w = hero_pre;
        if (w.key == hero_none || art_known_none(w.key))
        {
            /* an episode without a cover: its show's, as home draws it */
            if (hero_pre_show)
            {
                art_pin = hero_pre.key = hero_pre_show;
                hero_pre.how = AH_SHOW;
                hero_pre_show = 0;
            }
            else
                hero_pre_want = false;
            return true;
        }
        /* the cache's cover first, held by art_pin: home shows that one
           until the full-size one is in, never an empty panel behind a
           decode. Cached covers come at once; a decode cannot be
           interrupted and waits for a calm wheel, like the filling: one
           that overlapped the next start from silence held the disk,
           the sound 1.5-2 s late and the panel bare (DIAG snd on
           device) */
        bool calm = NOW_US() - ui_input_us >= HX_IDLE;
        if (art_missing(bigs, BIG_SLOTS, w.key)
            && (calm || idx_find(w.key) >= 0)
            && art_load(w.key, w.seek, w.path, w.how, true))
            return true;
        if (w.key == hero.key)
            hero_pre_want = false;
        else if (!hero_wanted || want_hero.key == w.key)
        {
            if (hero_load(&w, false, true))
                return true;
            if (calm && hero_load(&w, true, true))
                return true;    /* the next pass sees what came of it */
            /* no decode yet: a later pass, once the wheel is calm */
        }
    }
    art_what = "an artist's covers ahead";
    struct column *c = &cols[depth];
    if (!cols_busy && !ui.np_open && c->kind == K_ALBUMS && c->nfilt)
        for (int d = 0, n = 0; d < c->count && n < ALBUM_AHEAD; d++)
            for (int sg = 1; sg >= -1 && n < ALBUM_AHEAD; sg -= 2)
            {
                int k = c->sel + sg * d;
                if (k < 0 || k >= c->count || (d == 0 && sg < 0))
                    continue;
                n++;
                uint32_t key = c->items[k].key;
                if (art_missing(bigs, BIG_SLOTS, key) && art_can(key)
                    && art_load(key, c->items[k].seek, c->items[k].file, AH_SETTING, true))
                    return true;
            }
    art_what = "a thumbnail ahead";
    if (!cols_busy && !ui.np_open && c->kind == K_ALBUMS)
        for (int d = 1; d <= PREFETCH; d++)
            for (int sg = 1; sg >= -1; sg -= 2)
            {
                int k = c->sel + sg * d;
                if (k < 0 || k >= c->count)
                    continue;
                uint32_t key = c->items[k].key;
                int32_t seek = c->items[k].seek;
                if (art_missing(thumbs, THUMB_SLOTS, key) && art_can(key)
                    && art_load(key, seek, c->items[k].file, AH_SETTING, false))
                    return true;
            }
    art_what = "the filling";
    return hx_fill_job();
}

static void art_thread(void)
{
    struct queue_event ev;
    while (!art_quit)
    {
        unsigned long t0 = NOW_US();
        if (art_job())
        {
            /* in the way of a cover the screen still waits for */
            unsigned long dt = NOW_US() - t0;
            if (dt > aw_job_max && aw_waiting())
            {
                aw_job_max = dt;
                aw_job = art_what;
            }
            rb->yield();
            continue;
        }
        art_idle = true;
        /* poked during the pass (a launch, a cover asked as it ran):
           the wake would be lost in the wait, so pass again instead */
        if (!art_poked)
            rb->queue_wait_w_tmo(&art_q, &ev, art_deferred ? HZ / 10 : HZ / 4);
        art_poked = false;
        art_idle = false;
    }
}

void art_poke(void)
{
    if (art_quit)
        return;
    if (art_idle && !art_poked)
        rb->queue_post(&art_q, 1, 0);
    art_poked = true;       /* remembered over a pass under way */
}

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
    if (!rb->global_settings->tagcache_ram || rb->tagcache_is_in_ram())
    {
        since = 0;
        return false;
    }
    if (!since)
        since = *rb->current_tick | 1;
    return TIME_BEFORE(*rb->current_tick, since + 60 * HZ);
}

void hero_prefetch(void)
{
    static char last[MAX_PATH];
    struct mp3entry *id3 = playing_id3();
    if (!id3 || !id3->path[0] || !rb->strcmp(last, id3->path))
        return;
    rb->strlcpy(last, id3->path, sizeof(last));
    uint32_t key, show;
    track_cover(id3, &key, &show);
    if (!key)
        return;
    art_pin = key;
    if (key == hero.key)
        return;
    int how = is_book_file(id3->path) ? AH_SHOW
            : is_episode(id3->path) ? AH_EPISODE : AH_SETTING;
    want_set(&hero_pre, key, -1, id3->path, how);
    hero_pre_show = show;
    hero_pre_want = true;
    art_poke();
}

/* a frame starts: what it draws is what the loader works on next */
void art_frame_begin(void)
{
    art_frame++;
    n_want_big = n_want_th = 0;
    hero_wanted = false;
}

static int art_fade(const struct artslot *s)
{
    unsigned long dt = now_us - s->t;
    return dt >= T_ART_FADE * 1000ul ? 256 : ease((int)(dt * 256 / (T_ART_FADE * 1000ul)));
}

bool art_fading(void)
{
    return now_us - art_arrival < (T_ART_FADE + 40) * 1000ul;
}

/* a cover's pixels, NULL while it loads or when there is none: *none
   tells which. path: a track to look in instead of the album's tracks */
const fb_data *art_get(uint32_t key, int32_t seek, const char *path, int how,
                              bool big, int *fade, bool *none)
{
    *none = !key;
    if (!key)
        return NULL;
    struct artslot *s = big ? bigs : thumbs;
    int i = slot_of(s, big ? BIG_SLOTS : THUMB_SLOTS, key);
    if (i >= 0)
    {
        s[i].used = art_frame;
        *fade = art_fade(&s[i]);
        /* from the cache and not yet checked this session: wanted, for
           the loader to look at its source */
        int x = idx_find(key);
        if (x >= 0 && (aidx[x].v & 1) && !(aidx[x].v & IDX_CHECKED))
        {
            if (big && n_want_big < (int)ARRAYLEN(want_big))
                want_set(&want_big[n_want_big++], key, seek, path, how);
            else if (!big && n_want_th < WANT_THUMBS)
                want_set(&want_th[n_want_th++], key, seek, path, how);
            art_poke();
        }
        return (big ? big_px + i * ART_PX : thumb_px + i * THUMB_PX);
    }
    if (art_known_none(key))
    {
        /* an earlier session's answer, not yet looked at in this one:
           wanted, for the loader to see whether it stands */
        if (!(aidx[idx_find(key)].v & IDX_CHECKED))
        {
            if (big && n_want_big < (int)ARRAYLEN(want_big))
                want_set(&want_big[n_want_big++], key, seek, path, how);
            else if (!big && n_want_th < WANT_THUMBS)
                want_set(&want_th[n_want_th++], key, seek, path, how);
            art_poke();
        }
        *none = true;
        return NULL;
    }
    if (big && n_want_big < (int)ARRAYLEN(want_big))
        want_set(&want_big[n_want_big++], key, seek, path, how);
    else if (!big && n_want_th < WANT_THUMBS)
        want_set(&want_th[n_want_th++], key, seek, path, how);
    aw_ask(key);
    art_poke();
    return NULL;
}

void cover_get(uint32_t key, uint32_t ukey, int32_t seek, const char *path, int how,
                      bool big, struct cover *c)
{
    c->under = NULL;
    c->key = key;
    c->ukey = ukey;
    c->fade = c->ufade = 256;
    c->px = art_get(key, seek, path, how, big, &c->fade, &c->none);
    if (!ukey || (c->px && c->fade == 256))
        return;
    bool sn;
    c->under = art_get(ukey, seek, path, AH_SHOW, big, &c->ufade, &sn);
    if (c->px)
        return;
    c->px = c->under;
    c->key = ukey;
    c->fade = c->ufade;
    c->none = sn;
    c->under = NULL;
}

/* home's cover at full size, NULL until it is in */
const fb_data *hero_get(uint32_t key, int32_t seek, const char *path, int how,
                               int *fade)
{
    if (!key)
        return NULL;
    if (hero.key == key)
    {
        *fade = art_fade(&hero);
        return hero_px;
    }
    want_set(&want_hero, key, seek, path, how);
    hero_wanted = true;
    art_poke();
    return NULL;
}

/* the loader's memory, taken from the start of the interface's */
void art_carve(char **buf, size_t *size)
{
    char *p = *buf;
    aidx = (struct idxent *)(void *)p;      p += IDX_MAX * sizeof(struct idxent);
    hx = (uint32_t *)(void *)p;             p += HERO_SLOTS * sizeof(uint32_t);
    thumb_px = (fb_data *)(void *)p;        p += THUMB_SLOTS * THUMB_PX * sizeof(fb_data);
    big_px = (fb_data *)(void *)p;          p += BIG_SLOTS * ART_PX * sizeof(fb_data);
    art_tmp = (fb_data *)(void *)p;         p += ART_PX * sizeof(fb_data);
    thumb_tmp = (fb_data *)(void *)p;       p += THUMB_PX * sizeof(fb_data);
    scaled_px = (fb_data *)(void *)p;       p += ART_PX * sizeof(fb_data);
    hero_px = (fb_data *)(void *)p;         p += HERO_PX * sizeof(fb_data);
    hero_tmp = (fb_data *)(void *)p;        p += HERO_PX * sizeof(fb_data);
    hgp_px = (fb_data *)(void *)p;          p += HGP_SLOTS * HGP_PX * sizeof(fb_data);
    p = (char *)(((uintptr_t)p + 15) & ~(uintptr_t)15);
    art_scratch = p;                        p += ART_SCRATCH;
    *size -= p - *buf;
    *buf = p;
    art_quit = true;
}

/* the cache opens and the loader starts: on the way in */
void art_start(void)
{
    if (!art_quit)
        return;
    art_quit = art_poked = false;
    art_open();
    hx_open();
    ui_input_us = NOW_US();
    rb->queue_init(&art_q, false);
    art_tid = rb->create_thread(art_thread, art_stack, sizeof(art_stack), 0,
                                "covers" IF_PRIO(, PRIORITY_BACKGROUND)
                                IF_COP(, CPU));
    art_idle = !art_tid;    /* no thread: nothing will come, nothing to wait for */
}

/* the loader stops and the cache closes: on the way out, and before the
   disk goes over to USB */
void art_exit(void)
{
    if (art_quit)
        return;
    art_quit = true;
    if (art_tid)
    {
        rb->queue_post(&art_q, 1, 0);
        rb->thread_wait(art_tid);
    }
    rb->queue_delete(&art_q);
    art_close();
}

void art_log(int fd)
{
    rb->fdprintf(fd, "grid: %d tiles from the boot file, %d in the last save"
                     " (%d saves), %d bag walks (%d albums), %d slots swept\n",
                 hg_boot_n, hg_saved_n, hg_saves, hg_walks, hg_albums,
                 hg_swept);
    rb->fdprintf(fd, "panels: %srestored at boot, %d saves\n",
                 pp_boot ? "" : "not ", pp_saves);
    rb->fdprintf(fd, "covers on screen: longest wait %lu.%lu ms for one in the cache (at up=%lds;"
                     " %d of half a second and more), %lu.%lu ms for one to decode; the"
                     " loader's longest job in the way: %s, %lu.%lu ms\n",
                 MS(aw_max[1]), aw_max_up, aw_late, MS(aw_max[0]), aw_job, MS(aw_job_max));
    rb->fdprintf(fd, "full-size covers: %d in the cache, %d added by the filling"
                     " (album %d of %d%s), %d read (max %lu.%lu ms), %d decoded"
                     " (max %lu.%lu ms), %d written (max %lu.%lu ms), %d not\n",
                 hx_n, hf_filled, hf_i, hf_n, hf_off ? ", stopped" : "",
                 hst.rd, MS(hst.rd_max), hst.dec, MS(hst.dec_max),
                 hst.st, MS(hst.st_max), hst.st_bad);
    struct tagcache_stat *ts = rb->tagcache_get_stat();
    static const char *const commits[] = {
        "none yet", "written", "nothing new", "no buffer, next boot",
        "buffer too small, next boot", "cancelled", "failed" };
    rb->fdprintf(fd, "database: auto update %s, %d scans changed it, %d redone, "
                 "%d rebuilds\n",
                 rb->global_settings->tagcache_autoupdate ? "on" : "off",
                 ts->generation, db_regens, ts->rebuilds);
    rb->fdprintf(fd, "database: %d scans, last %ld ms; commit %s, "
                 "buffer %ld KB%s%s (%ld KB wanted)\n",
                 ts->scans, ts->scan_ticks * (1000 / HZ),
                 commits[ts->commit_result], ts->commit_buffer / 1024,
                 ts->commit_playing ? " beside playback" : "",
                 ts->commit_ram ? ", the RAM copy's" : "",
                 ts->commit_needed / 1024);
    /* the last load's outcome, not whether the copy is in RAM now: the
       log is written on USB, which the database has often seen first,
       freeing the copy for the files to change */
    static const char *const phases[] = {
        "idle", "boot commit", "deleted check", "scan", "commit",
        "searches wait", "dircache wait", "RAM load", "audio hold" };
    rb->fdprintf(fd, "database: now %s for %ld s (commit step %d/%d); "
                 "last full scan ms: boot commit %ld, deleted check %ld, scan %ld, commit %ld, "
                 "searches wait %ld, dircache wait %ld, RAM load %ld, "
                 "audio hold %ld (%d holds)\n",
                 phases[ts->phase], (*rb->current_tick - ts->phase_tick) / HZ,
                 ts->commit_step, tagcache_get_max_commit_step(),
                 ts->last_ticks[1] * (1000 / HZ), ts->last_ticks[2] * (1000 / HZ),
                 ts->last_ticks[3] * (1000 / HZ), ts->last_ticks[4] * (1000 / HZ),
                 ts->last_ticks[5] * (1000 / HZ), ts->last_ticks[6] * (1000 / HZ),
                 ts->last_ticks[7] * (1000 / HZ),
                 ts->last_ticks[8] * (1000 / HZ), ts->last_holds);
    static const char *const unready[] = {
        "never", "tag file open", "tag header", "master open", "RAM load",
        "removed" };
    rb->fdprintf(fd, "database: last scan %d same, %d changed, %d new, %d not "
                 "looked up (not ready), %d checked for removal; ready dropped "
                 "%d times, last: %s (tag %d, rc %d), ready now %s\n",
                 ts->scan_same, ts->scan_changed, ts->scan_new, ts->scan_unready,
                 ts->deleted_lookups,
                 ts->unready_count, unready[ts->unready_why], ts->unready_tag,
                 ts->unready_rc, ts->ready ? "yes" : "no");
    rb->fdprintf(fd, "database: %d column loads deferred while it worked\n",
                 db_defers);
    static const char *const rams[] = {
        "none tried", "loaded", "no memory", "read failed" };
    /* the block is the last one given, kept or not since: what it left
       the database to grow by is the difference */
    rb->fdprintf(fd, "database: RAM copy %s, %d loads, last %s; it takes %ld KB",
                 rb->global_settings->tagcache_ram ? "on" : "off",
                 ts->ram_loads, rams[ts->ram_result], ts->ram_wanted / 1024);
    if (ts->ram_block)
        rb->fdprintf(fd, ", in a %ld KB block (%ld KB to grow)\n",
                     ts->ram_block / 1024,
                     (ts->ram_block - ts->ram_wanted) / 1024);
    else if (ts->ram_result == TC_RAM_NOMEM)
        rb->fdprintf(fd, ", got no block (%ld KB free then)\n",
                     ts->ram_free / 1024);
    else
        rb->fdprintf(fd, "\n");
    rb->fdprintf(fd, "database: files looked up by path: %d on the RAM copy, %d not in it, %d by"
                     " reading the filename tag on disk\n",
                 ts->find_ram, ts->find_none, ts->find_disk);
    loads_log(fd);
    plload_log(fd);
    rb->fdprintf(fd, "\ncovers: %d decoded (max %lu.%lu ms, total %lu.%lu ms), %d without art, "
                     "%d read from the cache (max %lu.%lu ms, avg %lu.%lu ms), %d in the index, "
                     "%d found changed at their source\n",
                 ast.dec, MS(ast.dec_max), MS(ast.dec_sum), ast.none,
                 ast.rd, MS(ast.rd_max), MS(ast.rd ? ast.rd_sum / ast.rd : 0), aidx_n,
                 ast.again);
    rb->fdprintf(fd, "covers without art: %d known from earlier sessions, %d found still so, "
                     "%d looked for again; longest lookup that found none %lu.%lu ms; "
                     "%d files read looking for an embedded picture\n",
                 ast.kept, ast.same, ast.redo, MS(ast.none_max), ast.probed);
    sound_log(fd);
}


/* how much of pixel [p, p + 256) the span [a, b) covers, 1/256 units */
static int cover_of(int p, int a, int b)
{
    return clampi(MIN(p + 256, b) - MAX(p, a), 0, 256);
}

/* the square scaled into the rectangle (1/256 px) over the pixels
   [x0, x1) x [y0, y1) of dst, whose origin is the screen's: centred and
   cropped to fill, sampled bilinearly at 1/32 px, the edge pixels weighted
   by how much of them the rectangle covers */
void scale_cover(const fb_data *src, int s, fb_data *dst, int dstride,
                        int x0, int x1, int y0, int y1,
                        int x8, int y8, int w8, int h8, int32_t k, int alpha)
{
    int xc = x8 + w8 / 2, yc = y8 + h8 / 2;
    const int32_t lim = (s - 1) << 16;
    int32_t u0 = (s << 15) - 32768 + (int32_t)(((int64_t)(x0 * 256 + 128 - xc) * k) >> 8);
    int32_t v = (s << 15) - 32768 + (int32_t)(((int64_t)(y0 * 256 + 128 - yc) * k) >> 8);
    for (int y = y0; y < y1; y++, v += k)
    {
        int32_t vc = clampi(v, 0, lim);
        int sy0 = vc >> 16, fy = (vc >> 11) & 31, sy1 = MIN(sy0 + 1, s - 1);
        const fb_data *r0 = src + sy0 * s, *r1 = src + sy1 * s;
        int ay = alpha * cover_of(y * 256, y8, y8 + h8) / 256;
        fb_data *d = dst + y * dstride;
        int32_t u = u0;
        for (int x = x0; x < x1; x++, u += k)
        {
            int32_t uc = clampi(u, 0, lim);
            int sx0 = uc >> 16, fx = (uc >> 11) & 31, sx1 = MIN(sx0 + 1, s - 1);
            uint32_t t = ((spread(r0[sx0]) * (32 - fx) + spread(r0[sx1]) * fx) >> 5) & M_GRB;
            uint32_t b = ((spread(r1[sx0]) * (32 - fx) + spread(r1[sx1]) * fx) >> 5) & M_GRB;
            uint32_t c = ((t * (32 - fy) + b * fy) >> 5) & M_GRB;
            int a = ay;
            if (x == x0 || x == x1 - 1)
                a = a * cover_of(x * 256, x8, x8 + w8) / 256;
            put_px(d + x, c, a * 32 / 256);
        }
    }
}

/* so a cover at rest is scaled once */
static int scaled_w, scaled_h;

/* a cover drawn into a rectangle given in 1/256 px. On whole pixels at the
   square's own scale it is a plain copy; on whole pixels at another scale
   (Now Playing at rest) it is scaled once and then copied; only a cover on
   the move is scaled every frame. */
void blit_cover(const fb_data *src, int s, uint32_t key, int x8, int y8, int w8, int h8,
                       int alpha)
{
    if (w8 <= 0 || h8 <= 0 || alpha <= 0)
        return;
    unsigned long t0 = NOW_US();
    int32_t k = (int32_t)(((int64_t)s << 24) / MAX(w8, h8));   /* src px per px, 16.16 */
    bool whole = !((x8 | y8 | w8 | h8) & 255);
    int w = w8 >> 8, h = h8 >> 8;
    if (whole && k == 65536)
        blit(src + (s - h) / 2 * s + (s - w) / 2, s,
             x8 >> 8, y8 >> 8, w, h, alpha);
    else if (whole && s == ART_S && w <= ART_S && h <= ART_S)
    {
        if (scaled_key != key || scaled_w != w || scaled_h != h)
        {
            scale_cover(src, s, scaled_px, w, 0, w, 0, h, 0, 0, w8, h8, k, 256);
            scaled_key = key;
            scaled_w = w;
            scaled_h = h;
        }
        blit(scaled_px, w, x8 >> 8, y8 >> 8, w, h, alpha);
    }
    else
    {
        int x0 = MAX(x8 >> 8, bl_x0), x1 = MIN((x8 + w8 + 255) >> 8, bl_x1);
        int y0 = MAX(y8 >> 8, bl_y0), y1 = MIN((y8 + h8 + 255) >> 8, bl_y1);
        if (x0 < x1 && y0 < y1)
            scale_cover(src, s, fb, fb_stride, x0, x1, y0, y1, x8, y8, w8, h8, k, alpha);
    }
    us_art += NOW_US() - t0;
}
