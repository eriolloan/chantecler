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

/* Where a column's rows come from, and the walks the panels share. */

#ifndef _SHELL_LOADERS_H_
#define _SHELL_LOADERS_H_

/* the interface thread's scratch: a tag, a path, a second line */
extern char tcs_buf[TAG_MAXLEN + 32], fn_buf[MAX_PATH];
extern char sub_buf[2 * TAG_MAXLEN + 8];

/* ---------- the loaders ---------- */
/* each fills the column's arena, sorts it, and says whether it holds
   anything. All of them run on the interface's thread. */
bool load_tags(struct column *c);
bool load_shows(struct column *c);
bool load_episodes(struct column *c);
bool load_books(struct column *c);
bool load_chapters(struct column *c);

/* shows with an episode never played, as the last load counted them */
extern int shows_unread;

/* ---------- walking the database's files ---------- */
/* the episodes' and the books' database entries and paths, as the last
   walk over every file found them: their lists, the panels' walks and
   the menus read just these, not past a whole music library between
   two episodes. (The RAM database left the paths on disk then: a read
   an entry, held up to 0.7 s behind the audio buffering on device; it
   keeps them now.) Good while the database keeps
   its size: a scan adding or dropping files changes it, and sends the
   next walk over every file. */
enum { FW_EP, FW_BOOK, FW_KINDS };
#define FW_IDS 1024
#define FW_POOL (32u << 10)
struct fwlist {
    int32_t ids[FW_IDS];
    uint16_t off[FW_IDS];           /* each path, in pool */
    char pool[FW_POOL];
    int n;                          /* entries held */
    unsigned used;                  /* pool bytes held */
    bool full;                      /* more than it holds */
};

struct fwalk {
    struct tagcache_search *tcs;
    struct fwlist *l;               /* a full walk's finds; the cache's */
    int kind, i, total;
    bool cached, done;
};

/* l: where a walk over every file keeps its finds until it ends, the
   cache itself unless the walk spans frames (NULL) */
bool fw_begin(struct fwalk *w, int kind, struct tagcache_search *tcs, struct fwlist *l);
/* the walk over one list, stopping at budget_us; *done when it ends */
bool fw_next_in(struct fwalk *w, unsigned long t0, unsigned long budget_us, bool *done);
bool fw_next(struct fwalk *w);
void fw_end(struct fwalk *w);
/* a walk of this kind would read the disk: no cache stands */
bool fw_cold(int kind);
/* a scan changed the database: the walks start over */
void fw_forget(void);

/* books a panel lists at most */
#define BOOKS_MAX 64

/* ---------- episodes ---------- */
/* an episode's state, as the database holds it */
struct epinfo { int state; long len, at, mtime, last; };
void ep_read(struct tagcache_search *tcs, const char *path,
                    const struct mp3entry *cur, struct epinfo *e);

/* an episode's show, and its key; a show's key, salted apart from an
   album's */
uint32_t pod_key(uint32_t k, uint32_t salt);
/* a cover key: a name's alone; the album and who made it, so two albums
   of the same name keep their own covers; a track's folder, where it has
   no album; the playing track's */
uint32_t name_key(const char *s);
uint32_t album_key(const char *album, const char *artist);
uint32_t dir_key(const char *path);
uint32_t track_key(const struct mp3entry *id3);
uint32_t ep_untagged(const char *path, const char *artist, char *buf, size_t n);
uint32_t ep_show(struct tagcache_search *tcs, const char *path, char *buf, size_t n);

/* ---------- books ---------- */
/* the book a file belongs to, by its tags or its folder */
uint32_t book_of(const char *path, const char *album, char *buf, size_t n);
const char *id3_book_tag(const struct mp3entry *id3);
uint32_t entry_book(struct tagcache_search *tcs, const char *path,
                    char *buf, size_t n);

/* the open book's chapters, loaded apart from the columns so Now
   Playing can show them wherever the user stands */
extern struct arena barena;
void bcol_load(uint32_t key);
void bcol_copy(const struct column *s);
/* the chapter elapsed ms into the book, and the book's live chapter */
int chapter_at(const struct column *c, const struct mp3entry *cur, long el);
int book_live_at(struct column *c, const struct mp3entry *cur);
long book_left(const struct column *c);
/* ms into a track or a chapter, a skip back restarts it rather than
   leaving */
#define SKIP_THRESH 2000

/* ---------- shared ---------- */
/* milliseconds as minutes, rounded up; none under zero */
static inline long ms_min(long ms) { return (MAX(0, ms) + 59999) / 60000; }
/* minutes, then a duration in ms, as a row shows them; a row's second line */
void min_str(char *buf, size_t n, long min);
void dur_str(char *buf, size_t n, long ms);
const char *row_sub(const struct column *c, const struct item *it, char *buf, size_t n);
/* a long, clamped to what an item holds */
int32_t clamp32(long v);

#endif /* _SHELL_LOADERS_H_ */
