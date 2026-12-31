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

/* Up next: the queue as rows -- the playlist the core is playing, named
   a block at a time, or a book's chapters standing in for it while one
   plays. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/launch.h"
#include "shell/art.h"
#include "shell/drive.h"
#include "shell/loaders.h"
#include "shell/playlists.h"
#include "shell/stats.h"
#include "shell/widgets.h"
#include "shell/queue.h"

/* ---------- the queue ---------- */
/* the queue, over Now Playing */
struct column qcol;
struct arena qarena;
int q_first, q_amount;
/* A queue of more tracks than there is room for rows (a playlist of
   3 015, 1 958 rows on the device): the rows are a window on it, q_base
   tracks in, set around the track playing when Up next opens and kept
   while it is read again for one of its rows. Row k is still the track
   q_first + k, q_first counting the window in. Before, the rows were
   the queue's first: a track past them opened Up next on its last row,
   under another track's name, nothing after it. The window does not
   follow the wheel: what is further than half of it from the track
   playing is out of reach until Up next opens again. */
static int q_base;
/* Queue rows are named by the main loop, a few a pass (queue_step), and
   not by the frame that first shows them. A row's file is the playlist's
   to give, and the playlist reads its own file for every track whose
   place in the directory cache the core has not resolved yet: it does
   that in the background, from a few seconds after a queue starts, and
   only once that cache is built. Thirty-two such reads from one frame,
   behind a boot's own traffic on the drive, held the screen 0.66 s
   (measured on device). So a pass reads rows until its budget is spent,
   one at least; none from the drive while it is down, the loader being
   asked to wake it. A row not read yet shows empty.

   What shows is read first, then the rows around the selection, where
   the wheel is heading: at rest every row within reach is named before
   it is on screen.

   A row's title, artist and cover are the database's, looked up by path
   in its RAM copy as the row is read. A path the copy does not hold as
   written may be there in another case, which only a pass over every
   path tells (db_pass): made once the list is at rest. While the copy
   is on its way a row stands under its file's name, and is looked up
   when the copy is in. Where there is no copy to wait for (the setting
   off, no room for it), that pass is the only way and reads the drive:
   at rest as well, and never the drive down.

   A full arena lets the names made so far go; they are made again as
   above, unless a row is lifted and the rows are not in the playlist's
   order. */
#define Q_REACH     32                  /* rows named around a centre */
#define Q_ROW_STR   (MAX_PATH + 256)    /* a row's file, title and artist, at most */
#define QS_SPENT    4                   /* the pass's budget is */
/* what the database was asked of a row, in its sort field */
enum { QD_NONE,     /* nothing yet */
       QD_MISS,     /* its path, which the copy does not hold as written */
       QD_DONE };   /* found, or looked for in every way */

/* the d-th row out from row at: at, at + 1, at - 1, at + 2... */
static int q_near(int at, int d)
{
    return d & 1 ? at + (d + 1) / 2 : at - d / 2;
}

/* row k's file, and the name it shows until the database names it. False
   when that takes the drive and the drive is down: nothing is read. */
static bool queue_file(struct column *c, int k)
{
    struct item *it = &c->items[k];
    int idx = (q_first + k) % q_amount;
    bool cached = playlist_track_cached(NULL, idx);
    if (!cached && !disk_up())
        return false;
    unsigned long t0 = NOW_US();
    struct playlist_track_info info;
    it->name = "?";
    it->sort = QD_DONE;
    if (playlist_get_track_info(NULL, idx, &info) >= 0
        && (it->file = arena_str(c->ar, info.filename)))
    {
        it->name = pl_pretty(c->ar, it->file);
        it->key = is_episode(it->file) ? 0 : dir_key(it->file);    /* a show's: from the database */
        it->sort = QD_NONE;
    }
    queue_stat.rows++;
    if (!cached)
    {
        queue_stat.from_file++;
        queue_stat.read_us = MAX(queue_stat.read_us, NOW_US() - t0);
    }
    return true;
}

/* row k's title, artist and cover, by its path in the database's copy */
static void queue_title(struct column *c, int k)
{
    struct item *it = &c->items[k];
    struct tagcache_search tcs;
    it->sort = QD_MISS;
    if (!tagcache_find_index(&tcs, it->file))
        return;
    db_col = c;
    pltrack_hit(&tcs, k);
    tagcache_search_finish(&tcs);
    it->sort = QD_DONE;
}

/* how the database can be asked now */
enum { DB_NOT,      /* a commit holds it, or its copy is on its way */
       DB_PATH,     /* by path, at once: its copy is in RAM */
       DB_PASS };   /* by a pass off the drive: there is no copy to wait for */
static int db_how(void)
{
    const struct tagcache_stat *st = tagcache_get_stat();
    if (!st || !st->ready || st->commit_step)
        return DB_NOT;
    if (st->ramcache)
        return DB_PATH;
    return ram_coming() ? DB_NOT : DB_PASS;
}

int queue_step(unsigned long budget_us)
{
    struct column *c = &qcol;
    if (!ui.q_open || q_book || !c->count)
        return 0;
    unsigned long t0 = NOW_US();
    struct arena *a = c->ar;
    if (a->str_used && a->size - a->items_used - a->str_used < 2 * Q_REACH * Q_ROW_STR
        && lift.c != c)
    {
        for (int i = 0; i < c->count; i++)
        {
            struct item *it = &c->items[i];
            it->name = it->sub = it->file = NULL;
            it->fit_w = it->sfit_w = 0;
            it->sort = QD_NONE;
        }
        a->str_used = 0;
    }
    int db = db_how();
    /* what shows, then where the wheel is heading */
    int at[2] = { clampi((c->pos + 128) >> 8, 0, c->count - 1), c->sel };
    int res = 0, owed = 0;
    for (int j = 0; j < 2 && !(res & QS_SPENT); j++)
        for (int d = 0; d < Q_REACH; d++)
        {
            int k = q_near(at[j], d);
            if (k < 0 || k >= c->count)
                continue;
            struct item *it = &c->items[k];
            bool work = !it->name;
            if (work && !queue_file(c, k))
            {
                res |= QS_MORE;     /* the drive is waking */
                continue;
            }
            if (db == DB_PATH && it->file && it->sort == QD_NONE)
            {
                queue_title(c, k);
                work = true;
            }
            owed += it->sort == QD_MISS || (db == DB_PASS && it->sort == QD_NONE);
            if (!work)
                continue;
            res |= QS_NAMED;
            if (NOW_US() - t0 >= budget_us)
            {
                res |= QS_MORE | QS_SPENT;
                break;
            }
        }
    /* at rest and all read: the pass, for those the database owes a
       look in every case, or any look at all */
    if (owed && db && !(res & QS_MORE) && !col_moving(c))
    {
        if (db == DB_PASS && !disk_up())
            return res | QS_MORE;
        int n = 0;
        for (int j = 0; j < 2; j++)
            for (int d = 0; d < Q_REACH; d++)
            {
                int k = q_near(at[j], d);
                if (k < 0 || k >= c->count)
                    continue;
                struct item *it = &c->items[k];
                if (!it->file || it->sort == QD_DONE)
                    continue;
                it->sort = QD_DONE;
                it->fit_w = it->sfit_w = 0;
                /* the playlist's paths may name their volume, the database's not */
                pl_hs[n++] = (struct plhash){ path_hash(db_rel(it->file)), k };
            }
        db_col = c;
        db_pass(n, pltrack_path, pltrack_hit);
        queue_stat.passes++;
        res |= QS_NAMED;
    }
    queue_stat.step_us = MAX(queue_stat.step_us, NOW_US() - t0);
    return res & (QS_NAMED | QS_MORE);
}

/* a book's chapters stand in for the queue while one plays: the rows are
   bcol's own */
bool q_book;

/* PREV or NEXT was pressed over Up next: queue_follow() */
static bool q_follow;

/* the queue's column read again, its selection on row sel (-1: the
   track playing). False when there is nothing to list. */
bool queue_load(int sel)
{
    struct column *c = &qcol;
    int ch = book_live_at(&bcol, playing_id3());
    q_book = ch >= 0 && bcol.count > 1;
    q_amount = playlist_amount();
    if (q_amount <= 0 && !q_book)
        return false;
    memset(c, 0, sizeof(*c));
    c->two = true;
    q_follow = false;
    if (q_book)
    {
        c->kind = K_CHAPTERS;
        c->ar = &barena;
        c->items = bcol.items;
        c->count = bcol.count;
        c->sel = ch;
    }
    else
    {
        c->kind = K_QUEUE;
        c->ar = &qarena;
        qarena.items_used = qarena.str_used = 0;
        int n = MIN(q_amount, (int)(qarena.size / (sizeof(struct item) + 48)));
        c->items = arena_items(&qarena, n);
        memset(c->items, 0, n * sizeof(struct item));
        c->count = n;
        int now = playlist_get_display_index() - 1;
        q_base = clampi(sel >= 0 ? q_base : now - n / 2, 0, q_amount - n);
        q_first = (playlist_get_first_index(NULL) + q_base) % q_amount;
        c->sel = clampi(sel >= 0 ? sel : now - q_base, 0, n - 1);
    }
    c->pos = c->sel * 256;
    c->open_row = c->sel;
    tw_set(&c->open_tw, 256);
    c->close_row = -1;
    return true;
}

int queue_row_now(void)
{
    int k = playlist_get_display_index() - 1 - q_base;
    return !q_book && k >= 0 && k < qcol.count ? k : -1;
}

/* PREV or NEXT pressed with Up next open: its selection goes to the
   track or chapter that comes of it, once playback has it (the skip is
   a message to the audio thread). Under its menu, a lifted row or its
   Track Info, which are about a row, once they are gone; a row dropped
   keeps the selection, the list being read again. Nothing is asked
   twice: what plays when the wait runs out stays where it is. */
#define Q_FOLLOW_TICKS  (3 * HZ)
static int q_follow_from;       /* the row playing as the key was pressed */
static long q_follow_until;

static int q_row_playing(void)
{
    return q_book ? book_live_at(&bcol, playing_id3()) : queue_row_now();
}

void queue_follow(void)
{
    if (!ui.q_open)
        return;
    if (!q_follow)
        q_follow_from = q_row_playing();
    q_follow = true;
    q_follow_until = current_tick + Q_FOLLOW_TICKS;
}

bool queue_follow_step(void)
{
    if (!q_follow || !ui.q_open)
        return q_follow = false;
    if (ui.qm_open || lift.c == &qcol || ui.view)
        return false;
    int k = q_row_playing();
    if (k == q_follow_from)
    {
        q_follow = TIME_BEFORE(current_tick, q_follow_until);
        return false;
    }
    q_follow_from = k;      /* a second press may be on its way */
    if (k < 0)
        return queue_load(-1);  /* past the window: around the track */
    if (k == qcol.sel)
        return false;
    select_row(&qcol, k);
    return true;
}

void queue_show(bool open)
{
    if (open && !queue_load(-1))
        return;
    qm_reset();
    scene_capture();
    ui.q_open = open;
    if (open)
        seek_cancel();      /* the wheel is the rows' now */
    go(open ? TK_QUEUE_OPEN : TK_QUEUE_CLOSE, open ? "queue open" : "queue close");
}

void queue_back(void)
{
    if (!queue_load(qcol.sel))
        return;
    scene_capture();
    ui.q_open = true;
    go(TK_QUEUE_OPEN, "queue back");
}

void queue_play(void)
{
    if (q_book)
        book_start(qcol.sel, false);
    else
        playlist_start((q_first + qcol.sel) % q_amount, 0, 0);
    queue_show(false);
}

/* ---------- its menu ---------- */
/* a long SELECT on one of its rows opens a menu beside it, as the
   browser's does one level deeper; input.c fills and reads it, the loop
   opens it over time (qm_p) */
struct item qm_items[MENU_MAX];
struct column qmcol;
int qm_p;            /* 0..256, how far it is open, linear */
int qm_from;
unsigned long qm_t0;
int qm_k;            /* the Up next row it is for */
int qm_ep = -1;      /* its episode's database entry, -1 none */
bool qm_ep_done;     /* that episode counts as played */

/* Up next's menu, a row lifted, a rating being set: all let go */
void qm_reset(void)
{
    ui.qm_open = ui.rate_edit = false;
    if (lift.c == &qcol)
        lift.c = NULL;
    qm_p = 0;
}

/* ---------- the previous queue, and Music › Recent ---------- */
#define PQ_LOOK 32              /* tracks looked through for path2 */
#define PQ_V1 offsetof(struct pqinfo, path2)    /* written before path2 */
#define RECENT_TRACKS   100     /* the tracks heard last, the queue's row aside */

/* the queue's second cover: the first track of another folder, else the
   first other track; true once found in another folder */
static bool pq_second(char *path2, const char *path, const char *t)
{
    if (!strcmp(t, path))
        return false;
    const char *sa = strrchr(path, '/'), *sb = strrchr(t, '/');
    bool other = !sa || !sb || sa - path != sb - t
                 || strncmp(path, t, sa - path);
    if (other || !path2[0])
        strlcpy(path2, t, MAX_PATH);
    return other;
}

/* a queue kept without its second cover: from its control file's tracks */
static void pq_second_from_file(struct pqinfo *q)
{
    struct plreader r;
    char line[MAX_PATH + 16];
    int fd = open(PQ_FILE, O_RDONLY);
    if (fd < 0)
        return;
    pl_open(&r, fd);
    for (int n = 0; n < PQ_LOOK && pl_line(&r, line, sizeof(line)); )
    {
        /* A:index:position:path, Q: the same */
        char *p = line;
        if ((p[0] != 'A' && p[0] != 'Q') || p[1] != ':')
            continue;
        n++;
        for (int colons = 0; *p && colons < 3; p++)
            colons += *p == ':';
        if (*p && pq_second(q->path2, q->path, p))
            break;
    }
    close(fd);
}

/* Recent's lists are to be read again (recent_sync), by the loop: the
   queue may have been replaced on the loader's thread, which leaves the
   lists alone */
static bool recent_stale;

/* a queue replaced or taken back: Recent's lists read again, each on the
   row it was on */
void recent_sync(void)
{
    for (int d = 0; d <= depth; d++)
    {
        struct column *c = &cols[d];
        if (!c->recent || !c->count)
            continue;
        int s = c->sel;
        int sort = c->items[s].sort;
        static char file[MAX_PATH];     /* the arena is rewritten */
        if (sort != RC_PREV)
            strlcpy(file, c->items[s].file, sizeof(file));
        load_column(c);
        for (int i = 0; i < c->count; i++)
            if (c->items[i].sort == sort
                && (sort == RC_PREV || !strcmp(c->items[i].file, file)))
            {
                s = i;
                break;
            }
        col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
        header_for(d);
    }
}

/* the loop's pass over a replacement made off its thread */
bool recent_settle(void)
{
    if (!recent_stale || launch_waiting())
        return false;
    recent_stale = false;
    recent_sync();
    return true;
}

/* the queue in place and where it stands, when it plays music: playing,
   or stopped where a resume would start */
static bool pq_capture(struct pqinfo *q)
{
    struct mp3entry *id3 = playing_id3();
    const char *path;
    if (id3)
    {
        int index;
        playlist_get_resume_info(&index);
        q->index = index;
        q->elapsed = id3->elapsed;
        q->offset = id3->offset;
        path = id3->path;
        const char *rel = db_rel(path);
        q->crc = crc_32(rel, strlen(rel), -1);
    }
    else
    {
        resume_find();
        if (!resume_ok)
            return false;
        struct system_status *gs = &global_status;
        id3 = &resume_id3;
        path = resume_path;
        q->index = gs->resume_index;
        q->crc = gs->resume_crc32;
        q->elapsed = gs->resume_elapsed;
        q->offset = gs->resume_offset;
    }
    if (is_episode(path) || is_book_file(path))
        return false;
    q->amount = playlist_amount();
    q->key = track_key(id3);
    struct playlist_track_info ti;
    q->path2[0] = '\0';
    for (int i = 1; i < MIN(q->amount, PQ_LOOK + 1); i++)
    {
        if (playlist_get_track_info(NULL, (q->index + i) % q->amount, &ti) != 0)
            break;
        if (pq_second(q->path2, path, ti.filename))
            break;
    }
    strlcpy(q->path, path, sizeof(q->path));
    strlcpy(q->title, id3->title ? id3->title : leaf_name(path),
                sizeof(q->title));
    return true;
}

/* written beside and renamed over (decision 35): a write that fails
   leaves the fiche that was there */
bool pq_write(const struct pqinfo *q)
{
    int fd = open(PQ_INFO ".new", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    bool ok = write(fd, q, sizeof(*q)) == (ssize_t)sizeof(*q);
    ok = close(fd) == 0 && ok;
    if (ok)
        ok = rename(PQ_INFO ".new", PQ_INFO) == 0;
    if (!ok)
        remove(PQ_INFO ".new");
    return ok;
}

bool pq_read(struct pqinfo *q)
{
    int fd = open(PQ_INFO, O_RDONLY);
    if (fd < 0)
        return false;
    ssize_t n = read(fd, q, sizeof(*q));
    bool ok = n == (ssize_t)sizeof(*q) || n == (ssize_t)PQ_V1;
    if (n == (ssize_t)PQ_V1)
        q->path2[0] = '\0';
    close(fd);
    /* a swap cut between its renames left the queue under PQ_TMP and
       nothing under PQ_FILE: taken back as the kept queue. The fiche
       read above described it when the cut came after the second
       rename; where the queue stood is all that may be off. */
    if (ok && !file_exists(PQ_FILE) && file_exists(PQ_TMP))
        rename(PQ_TMP, PQ_FILE);
    return ok && file_exists(PQ_FILE);
}

/* the previous queue takes the place of the one in place, which becomes
   the previous one when it played music */
bool pq_swap(void)
{
    struct pqinfo prev, cur;
    if (!pq_read(&prev))
        return false;
    bool keep = pq_capture(&cur);
    if (audio_status())
        audio_stop();
    bool ok;
    /* each rename over what holds the name, never a remove first: cut
       between the two, the file removed had nothing in its place */
    if (keep)
    {
        ok = rename(PLAYLIST_CONTROL_FILE, PQ_TMP) == 0
             && rename(PQ_FILE, PLAYLIST_CONTROL_FILE) == 0
             && rename(PQ_TMP, PQ_FILE) == 0
             && pq_write(&cur);
    }
    else
    {
        ok = rename(PQ_FILE, PLAYLIST_CONTROL_FILE) == 0;
        remove(PQ_INFO);
    }
    /* the core resumes the playlist at the status' index */
    struct system_status *gs = &global_status;
    gs->resume_index = prev.index;
    gs->resume_crc32 = prev.crc;
    gs->resume_elapsed = prev.elapsed;
    gs->resume_offset = prev.offset;
    return ok && playlist_resume() != -1;
}

/* a new queue, as playlist_create makes it; the one it replaces kept
   when it played music. That one is read while it still plays (stopped,
   where it stood comes off the disk with its track's tags), then
   stopped: left playing, it refills the buffer under the control file's
   writes and a launch waits 0.6-3 s behind it (measured on device), and
   a playlist's file borrows the audio buffer, which restarts and
   rebuffers it. */
int queue_new(const char *dir, const char *file)
{
    struct pqinfo q;
    bool keep = pq_capture(&q);
    if (audio_status() & AUDIO_STATUS_PLAY)
        audio_stop();
    if (!snd_armed()
        && mixer_channel_status(PCM_MIXER_CHAN_PLAYBACK) != CHANNEL_PLAYING)
        snd_start('q');
    int r = playlist_create(dir, file);
    if (r != -1 && keep && file_exists(PLAYLIST_CONTROL_FILE ".old"))
    {
        /* over the previous one, which goes as the name is taken: cut
           before, it is still there */
        if (rename(PLAYLIST_CONTROL_FILE ".old", PQ_FILE) == 0)
            pq_write(&q);
        recent_stale = true;
    }
    return r;
}

/* a track heard, unless it is listed already (the one playing is, ahead
   of the database's own record of it). Its second line is the artist
   and the album, its cover the album's, keyed as a playlist's track
   keys it; aartist may be sub_buf, which the line is built in after. */
static void recent_add(struct column *c, int first, const char *title, const char *artist,
                       const char *album, const char *aartist, const char *file)
{
    struct arena *a = c->ar;
    for (int i = first; i < c->count; i++)
        if (!strcasecmp(db_rel(c->items[i].file), db_rel(file)))
            return;
    struct item *it = arena_items(a, 1);
    if (!it)
        return;
    memset(it, 0, sizeof(*it));
    it->key = album_key(album, aartist);
    if (!it->key)
        it->key = dir_key(file);
    int n = 0;
    if (artist[0])
        n = MIN((int)strlcpy(sub_buf, artist, TAG_MAXLEN), TAG_MAXLEN - 1);
    if (album[0])
    {
        if (n)
            n += strlcpy(sub_buf + n, " \xc2\xb7 ", sizeof(sub_buf) - n);
        strlcpy(sub_buf + n, album, sizeof(sub_buf) - n);
    }
    else
        sub_buf[n] = '\0';
    it->sub = arena_str(a, sub_buf);
    it->file = arena_str(a, file);
    /* no title tag: the file's name, as Now Playing shows it */
    it->name = title[0] ? arena_str(a, title)
               : it->file ? strrchr(it->file, '/') + 1 : NULL;
    if (!it->name || !it->sub || !it->file)
    {
        a->items_used -= sizeof(struct item);
        return;
    }
    c->count++;
}

/* the queue replaced last, then the tracks heard last, podcasts and
   books aside: the ones the database saw played last, the one playing
   first, as the database takes its play only later */
bool load_recent(struct column *c)
{
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    struct pqinfo q;
    struct item *it;
    if (pq_read(&q) && (it = arena_items(a, 1)))
    {
        if (!q.path2[0])
            pq_second_from_file(&q);
        memset(it, 0, sizeof(*it));
        it->name = "Previous Queue";
        snprintf(sub_buf, sizeof(sub_buf), "%ld track%s \xc2\xb7 %s", (long)q.amount,
                     q.amount == 1 ? "" : "s", q.title);
        it->sub = arena_str(a, sub_buf);
        it->file = arena_str(a, q.path);
        it->key = q.key;
        if (q.path2[0] && (it->file2 = arena_str(a, q.path2)))
            it->key2 = dir_key(q.path2);
        it->seek = -1;
        it->sort = RC_PREV;
        c->count++;
    }
    int first = c->count;
    struct tagcache_search tcs;
    if (!tagcache_search(&tcs, tag_filename))
        return c->count > 0;
    static struct { long lp; int idx; } top[RECENT_TRACKS];
    static char alb_buf[TAG_MAXLEN], art_buf[TAG_MAXLEN];
    int nt = 0;
    while (tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        long lp = tagcache_get_numeric(&tcs, tag_lastplayed);
        if (lp <= 0 || (nt == RECENT_TRACKS && lp <= top[nt - 1].lp)
            || is_episode(tcs_buf) || is_book_file(tcs_buf))
            continue;
        int i = nt < RECENT_TRACKS ? nt++ : nt - 1;
        for (; i > 0 && top[i - 1].lp < lp; i--)
            top[i] = top[i - 1];
        top[i].lp = lp;
        top[i].idx = tcs.idx_id;
    }
    struct mp3entry *cur = playing_id3();
    if (cur && cur->path[0] && !is_episode(cur->path) && !is_book_file(cur->path))
    {
        const char *ar = cur->albumartist ? cur->albumartist : cur->artist;
        strlcpy(sub_buf, ar ? ar : "", TAG_MAXLEN);
        recent_add(c, first, cur->title ? cur->title : "", cur->artist ? cur->artist : "",
                   cur->album ? cur->album : "", sub_buf, cur->path);
    }
    for (int i = 0; i < nt && c->count - first < RECENT_TRACKS; i++)
    {
        int x = top[i].idx;
        if (!idx_tag(&tcs, x, tag_filename, fn_buf, sizeof(fn_buf)))
            continue;
        if (!idx_tag(&tcs, x, tag_title, tcs_buf, sizeof(tcs_buf)))
            tcs_buf[0] = '\0';
        if (!idx_tag(&tcs, x, tag_album, alb_buf, sizeof(alb_buf)))
            alb_buf[0] = '\0';
        if (!idx_tag(&tcs, x, tag_artist, art_buf, sizeof(art_buf)))
            art_buf[0] = '\0';
        if (!idx_tag(&tcs, x, tag_albumartist, sub_buf, TAG_MAXLEN))
            strlcpy(sub_buf, art_buf, TAG_MAXLEN);
        recent_add(c, first, tcs_buf, art_buf, alb_buf, sub_buf, fn_buf);
    }
    tagcache_search_finish(&tcs);
    return c->count > 0;
}
