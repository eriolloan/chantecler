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

/* The playlists: the catalog, a playlist's tracks, and making them. */

#ifndef _SHELL_PLAYLISTS_H_
#define _SHELL_PLAYLISTS_H_

/* the most a playlist lists; it plays whole either way */
#define PL_TRACKS   8192
/* the playlists' first row's sort, and an empty playlist's only row's */
#define PL_NEW      (-1)
#define PT_ADD      (-1)

/* the playlist whose tracks are listed */
extern char pl_file[MAX_PATH];

/* ---------- the catalog ---------- */
/* where the core keeps the playlists */
const char *pl_dir(void);
bool is_playlist(const char *name);
/* New Playlist, then the catalog; and the catalog alone */
bool load_playlists(struct column *c);
bool pl_rows(struct column *c);
/* a playlist's tracks, named from the database where it knows them */
bool load_pltracks(struct column *c);
/* how many the catalog holds, counted off the disk */
int pl_count(void);

/* ---------- naming the tracks, a slice a frame ---------- */
/* with the database on disk a pass takes seconds: the rows show under
   their files' names at once and the pass names them as it finds them */
struct plfind {
    struct column *c;
    struct tagcache_search tcs;
    int n, left, hashed;
    bool on, searching, hashing;
};
extern struct plfind plf;
bool plf_step(unsigned long budget_us);
void plf_stop(void);
/* the pass started on c: it hashes c's rows, then names them */
void plf_start(struct column *c);

/* ---------- a path, hashed, against the database ---------- */
/* a playlist's lines are paths; the database is searched once over all
   of them rather than looked up line by line */
struct plhash { uint32_t h; int i; };
extern struct plhash pl_hs[PL_TRACKS];
uint32_t path_hash(const char *s);
int cmp_plhash(const void *a, const void *b);
/* n paths from path(i), hit(tcs, i) for each the database knows */
void db_pass(int n, const char *(*path)(int), void (*hit)(struct tagcache_search *, int));
/* What the slowest open of a playlist's tracks cost, told apart: the
   file, read and turned into rows, against the database pass that names
   them. The two have nothing in common to cure, hence the split. */
struct plload {
    unsigned long us, file_us, name_us, line_us, res_us, row_us;
    int tracks, bytes;
};
extern struct plload plload;
void plload_log(int fd);
/* the rows of c from from on that the screen shows, named now */
void pl_name_now(struct column *c, int from);
/* a row's name tidied and its folder's key, done once, off the press */
void pl_dress(struct arena *a, struct item *it);
/* c's titles, owed since the database's copy was out, asked for again */
void pl_name_late(struct column *c);
/* a line of a playlist, made absolute against its folder */
const char *pl_keep(struct arena *a, const char *dir, char *line, char *scratch, int size);
void pl_resolve(const char *dir, char *line, char *out, int size);
/* a track's folder, keyed as its cover is */
uint32_t dir_key(const char *path);
/* the column a database pass is naming */
extern struct column *db_col;

/* the playlist rows' covers, by their first two tracks */
const char *pl_head_path(int i);
void pl_head_hit(struct tagcache_search *tcs, int i);
/* a queue's or a playlist's track, named from its entry */
const char *pltrack_path(int i);
void pltrack_hit(struct tagcache_search *tcs, int i);

/* ---------- the rows checked ---------- */
/* a playlist's tracks are checked by their place in the list */
struct psel {
    bool on;
    int n, last;
    int moving;             /* lifted as one row: how many it stands for */
    uint8_t bits[PL_TRACKS / 8];
};
extern struct psel psel;
bool psel_has(int k);
void psel_set(int k, bool on);
void psel_start(int k);
void psel_end(void);

/* ---------- a row lifted ---------- */
/* the wheel moves it among its list's rows from floor on, until dropped */
void lift_start(struct column *c, int floor, void (*fill)(struct column *, int));
void lift_step(int dir);
void lift_drop(bool keep);

/* ---------- reading a playlist file ---------- */
/* a playlist read line by line, through the one buffer the readers share
   (playlists.c): the interface's thread reads one file at a time */
struct plreader { int fd, n, at; bool first, no_nl; };
void pl_open(struct plreader *r, int fd);
bool pl_line(struct plreader *r, char *line, int size);
/* a path as a row shows it: the name, no folder, no extension */
const char *pl_pretty(struct arena *a, const char *file);
/* the file of a playlist named name.ext */
void pl_name_path(const char *name, const char *ext, char *buf, size_t n);
/* a name the catalog does not hold yet, from hint */
const char *pl_new_name(const char *hint);
/* n paths appended to the playlist at path; *dup takes those already in */
int pl_append(const char *path, int n, const char *(*get)(int), int *dup);
/* what was added, said */
void added_toast(int added, int dup, const char *name);

/* ---------- writing one again ---------- */
/* a playlist's tracks counted and placed: how many, at most PL_TRACKS,
   -1 when unread; its length in size. Track i spans pl_hs[i].h to
   pl_hs[i].i, the lines written for it included. */
int pl_scan(int fd, int32_t *size);
/* bytes from to to of in, onto out; a line break after them when nl and
   they end without one */
bool pl_copy(int in, int out, int32_t from, int32_t to, bool nl);
#define DROP_SEL    (-2)    /* pl_rewrite's drop: the rows checked */
/* the open playlist written again, its tracks in c's order but row
   drop's; false when it could not be, the file left as it was */
bool pl_rewrite(const struct column *c, int drop);

/* ---------- naming one ---------- */
/* a name a file can have, one the keyboard can show whole */
bool pl_name_ok(const char *s);
/* s without its spaces at either end, in name (KB_MAX + 1 bytes);
   false, said, when a file can't be named so */
bool pl_trim(const char *s, char *name);
/* whether the catalog already holds one named so */
bool pl_exists(const char *name);

/* ---------- making them ---------- */
void pl_new_open(void);
void pl_rename_open(void);
void pl_delete(void);
void pl_track_remove(void);
/* a lifted row dropped, among the playlists or a playlist's tracks */
bool pl_move_handle(long b);
void grp_lift(void);
void grp_drop(bool keep);
/* Add to Playlist: the picker, and what it adds */
void pick_open(void);
void pick_add(const struct item *it);
/* Save as Playlist, from Up next */
bool q_save_done(const char *s);
/* the catalog read again, a name selected */
void pl_sync(const char *written, const char *sel);
/* a playlist made: last in the order kept */
void pl_order_add(const char *name, const char *ext);

#endif /* _SHELL_PLAYLISTS_H_ */
