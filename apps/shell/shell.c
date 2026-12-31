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

/* The interface: home, the library, Now Playing and Settings, on a scene
   of sliding columns. The core hands it the screen once, at boot
   (shell_screen), and it keeps it. No file or plugin browser: the files
   are the computer's business.

   - Music columns from the real database: Artist / Album / Genre, then
     albums, then tracks (a genre goes straight to its tracks). Columns slide
     between fixed slots, the title slides at its own pace, the active
     column's selection sits on a fixed focus line and opens its row's
     margins; the passive column sits under a header block, on the active
     column's row grid, its labels flushed right and muted. Deeper levels
     drop the title: the artist / album name heads the screen, and an
     album's tracks run full width under its cover.
   - Settings: the System panel's settings, inline (switch, slider that
     captures the wheel, choice row, headers); its other rows open the
     core's screens.
   - Now Playing, opened by a long press on PLAY, staggered in. The wheel
     sets the volume (a ring over the cover), SELECT starts a lookup in the
     track (wheel, SELECT to jump, MENU to cancel), a held PREV / NEXT
     winds, a long SELECT brings the chips (shuffle, repeat and, for a
     podcast or an audiobook, the speed), a long PLAY the queue.
   - Podcasts: shows, then episodes; a long SELECT marks one played or
     unplayed again.
   - Album covers: a thumbnail on every album row, the cover over an
     album's tracks and in Now Playing. A background thread decodes each
     cover once into ROCKBOX_DIR/covers, then only reads it back.

   Every frame is drawn in full straight into the framebuffer: lcd_update()
   copies it out to the DMA buffer, so the next frame can be drawn while the
   LCD is still being fed. Frame times are logged per animation to
   ROCKBOX_DIR/frames.txt each time the interface hands the screen over,
   with a breakdown of every frame that came late.

   Colours, sizes and positions are the "Plat" theme of the Penpot mock-ups;
   the fonts are Red Hat Display converted with tools/convttf. */

#include "plugin.h"
#include "cuesheet.h"
#include "root_menu.h"
#include "menus/exported_menus.h"
#include "shell/shell.h"
#include "shell/chrome.h"
#include "shell/toast_art.h"
#include "shell/grid.h"
#include "shell/home.h"
#include "shell/input.h"
#include "shell/queue.h"
#include "shell/npdraw.h"
#include "shell/rows.h"
#include "shell/scene.h"
#include "shell/shows.h"
#include "shell/langs.h"
#include "shell/usbscreen.h"
#include "shell/views.h"
#include "shell/shell_internal.h"
#include "shell/prefs.h"
#include "shell/launch.h"
#include "shell/addtracks.h"
#include "shell/art.h"
#include "shell/drive.h"
#include "shell/layout.h"
#include "shell/loaders.h"
#include "shell/marks.h"
#include "shell/playlists.h"
#include "shell/stats.h"
#include "shell/widgets.h"
#include "powermgmt.h"
#include "power.h"
#include "backlight.h"
#include "option_select.h"
#include "pcmbuf.h"
#include "mv.h"
#include "timefuncs.h"
#include "misc.h"
#include "stall.h"
#include "fixedpoint.h"
#include "bitmaps/usb_dock.h"
#include "boot_art.h"
#include "button.h"
#include "storage.h"
#include "codec_thread.h"   /* the codec thread's priority, in the frame log */
#include "rolo.h"
#include "language.h"
#include "lang.h"
#include "png_load.h"

/* the CPU idles at a quarter of its speed: a button keeps it up for a
   second, nothing more, so a cover fading in later was drawn at 54 MHz.
   Each thread holds its own boost: *up is its state. */
void boost(bool *up, bool on)
{
#if defined(HAVE_ADJUSTABLE_CPU_FREQ) && !defined(SIMULATOR) && !defined(CPU_BOOST_LOGGING)
    if (*up != on)
    {
        *up = on;
        cpu_boost(on);
    }
#else
    (void)up;
    (void)on;
#endif
}

#define SCROLL_TAU  75      /* ms, time constant of the list chasing its target */

/* ---------- screen ---------- */

/* a path's last part; the whole of it without a slash: a track being
   loaded has an empty path for a moment (a NULL + 1 crashed Now Playing
   in the simulator) */
const char *leaf_name(const char *path)
{
    const char *sl = strrchr(path, '/');
    return sl ? sl + 1 : path;
}

/* ---------- data ---------- */
/* four of lists, and a context menu one deeper than the last */
struct column cols[MAX_LEVELS];
struct arena arenas[MAX_LEVELS];
struct header hdrs[MAX_LEVELS];
int depth;           /* current level */
bool cols_busy;      /* a column is being loaded: no art prefetch */

/* the screens and overlays, all of them; shell_internal.h names them */
struct shell_ui ui = { .section = H_MUSIC };

struct item root_items[ROOT_N] = {
    { .name = "Artist" }, { .name = "Album" }, { .name = "Genre" }, { .name = "Recent" },
};
static const char *const root_ctx[] = { "by artist", "by album", "by genre",
                                        "recently played" };

/* ---------- context menus ---------- */
#define MENU_SEP_H  9
struct item menu_items[MENU_MAX];    /* the browser's menu */
struct liftrow lift;
int rate_v;          /* 0..10, half stars */

int n_playlists;
char pod_art_path[MAX_PATH];     /* an episode of the show listed */
const char *soon_ctx, *soon_count;   /* what an empty page says */
bool soon_db;    /* Podcasts' or Audiobooks' list waits on the database */
bool soon_ram;   /* on its copy in RAM alone: the update under way is not waited for */

void *arena_items(struct arena *a, size_t n)
{
    size_t need = n * sizeof(struct item);
    if (a->items_used + need + a->str_used > a->size)
        return NULL;
    void *p = a->base + a->items_used;
    a->items_used += need;
    return p;
}

const char *arena_str(struct arena *a, const char *s)
{
    size_t n = strlen(s) + 1;
    if (a->items_used + a->str_used + n > a->size)
        return NULL;
    a->str_used += n;
    char *d = a->base + a->size - a->str_used;
    memcpy(d, s, n);
    return d;
}

int cmp_name(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    return strcasecmp(x->name, y->name);
}

int cmp_track(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    if (x->sort != y->sort)
        return x->sort - y->sort;
    return strcasecmp(x->name, y->name);
}

/* a genre's tracks: by artist and album, then in album order */
int cmp_genre_track(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    int r = strcasecmp(x->sub ? x->sub : "", y->sub ? y->sub : "");
    return r ? r : cmp_track(a, b);
}

/* one tag of the entry the search stands on; "<Untagged>" counts as none */
bool entry_tag(struct tagcache_search *tcs, int tag, char *buf, long n)
{
    return tcs->idx_id >= 0 && tagcache_retrieve(tcs, tcs->idx_id, tag, buf, n)
           && buf[0] && buf[0] != '<';
}

/* ---------- Music › Recent ---------- */
#define PQ_LOOK 32              /* tracks looked through for path2 */
#define PQ_V1 offsetof(struct pqinfo, path2)    /* written before path2 */
enum { RC_TRACK, RC_PREV };     /* Recent's rows: a track, the queue */
#define RECENT_TRACKS   100     /* the tracks heard last, the queue's row aside */

/* Recent's first row, the queue kept: not a track of the list */
bool rc_prev(const struct column *c, int k)
{
    return c->recent && c->items[k].sort == RC_PREV;
}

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

void col_place(struct column *c, int s);
void header_for(int d);
bool load_column(struct column *c);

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

/* the queue in place and where it stands, when it plays music: playing,
   or stopped where a resume would start */
bool pq_capture(struct pqinfo *q)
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

bool pq_write(const struct pqinfo *q)
{
    int fd = open(PQ_INFO, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    bool ok = write(fd, q, sizeof(*q)) == (ssize_t)sizeof(*q);
    close(fd);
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
    return ok && file_exists(PQ_FILE);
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

static bool idx_tag(struct tagcache_search *tcs, int idx, int tag, char *buf, long n)
{
    return tagcache_retrieve(tcs, idx, tag, buf, n) && buf[0] && buf[0] != '<';
}

/* an episode's saved spot, read fresh at launch: handed to the core
   before the buffering, which then starts at the resume byte instead of
   the file's first. The core's autoresume learns the spot only once the
   track is being buffered from byte 0. */
void ep_spot(int idx, long *el, long *off)
{
    *el = *off = 0;
    struct tagcache_search tcs;
    if (idx < 0 || !tagcache_search(&tcs, tag_filename))
        return;
    tcs.idx_id = idx;
    *el = MAX(0, tagcache_get_numeric(&tcs, tag_lastelapsed));
    *off = MAX(0, tagcache_get_numeric(&tcs, tag_lastoffset));
    tagcache_search_finish(&tcs);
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
static bool load_recent(struct column *c)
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

/* the art loader prefetches from the list on screen: not while it is
   half built, which it is while the database reads yield */

/* The RAM copy is out from the commit until it is reloaded: a search
   opened then reads the indexes on disk, against the indexer's own
   reads and writes, and one column load so held handle() 15.4 s on
   device. (A search opened on the copy before that pins it: the
   commit waits, the search stays in RAM.) Such a column waits empty
   instead, and db_watch redoes it the moment the copy is back. */
static bool db_cols_wait;

bool db_blocked(void)
{
    struct tagcache_stat *st = tagcache_get_stat();
    return st && !st->ramcache && (st->updating || st->commit_step > 0);
}

bool load_column(struct column *c)
{
    launch_settle();    /* a launch under way reads a list's rows */
    if (plf.c == c)
        plf_stop();
    c->stale = false;
    /* A playlist's rows are its file's lines, which the database has no
       say in: only their titles come from it, and they come a slice a
       frame. It shows its rows and asks to be read again when the copy
       is back, rather than stand empty for the commit. */
    if (db_blocked()
        && c->kind != K_SHOWS && c->kind != K_EPISODES && c->kind != K_BOOKS
        && c->kind != K_CHAPTERS && c->kind != K_PLAYLISTS
        && c->kind != K_PLTRACKS)
    {
        c->count = 0;
        c->stale = true;
        db_cols_wait = true;
        db_defers++;
        return true;
    }
    unsigned long t0 = NOW_US();
    bool up = storage_disk_is_active();
    cols_busy = true;
    bool ok = c->kind == K_SHOWS ? load_shows(c)
            : c->kind == K_EPISODES ? load_episodes(c)
            : c->kind == K_BOOKS ? load_books(c)
            : c->kind == K_CHAPTERS ? load_chapters(c)
            : c->recent ? load_recent(c)
            : c->kind == K_PLAYLISTS ? load_playlists(c)
            : c->kind == K_PLTRACKS ? load_pltracks(c) : load_tags(c);
    cols_busy = false;
    load_note(c->recent ? K_ROOT : c->kind, up, NOW_US() - t0);
    if (c->kind == K_PLTRACKS && db_blocked())
    {
        c->stale = true;        /* its titles are owed, its rows are there */
        db_cols_wait = true;
        db_defers++;
    }
    return ok;
}

/* ---------- rows ---------- */
bool row_is_header(const struct column *c, int k)
{
    return (c->kind == K_PANEL && c->ps->rows[k].kind == P_HEADER)
           || (c->kind == K_MENU && c->items[k].sort == MA_SEP);
}

/* rows with a line under their label are two lines high: a menu's with
   a value, Battery's switch with what it is for */
bool row_tall(const struct column *c, int k)
{
    if (c->kind == K_PANEL)
        return c->ps->rows[k].kind == P_SETTING && c->ps->rows[k].off == OFF_BIG_BATT;
    return c->kind == K_MENU && (c->items[k].sort == MA_PAUSE || c->items[k].sort == MA_RATING);
}

/* how much the selection box covers row k at the animated position */
int row_cover(const struct column *c, int k)
{
    int d = k * 256 - c->pos;
    if (d < 0) d = -d;
    return row_is_header(c, k) ? 0 : clampi(256 - d, 0, 256);
}

/* how open row k's margins are, 0..256, eased: the closing row runs the
   opening's curve backwards */
int row_open(const struct column *c, int k)
{
    if (k == c->open_row) return ease(tw_lin(&c->open_tw, now_us));
    if (k == c->close_row) return ease(tw_lin(&c->close_tw, now_us));
    return 0;
}

/* albums, shows, the episodes under way, books, playlists with their
   tracks and a genre's tracks lead their rows with their cover: two-line
   rows, whether they have a detail */
bool thumbs_in(const struct column *c)
{
    return c->kind == K_ALBUMS || c->kind == K_SHOWS || (c->kind == K_EPISODES && !c->show)
           || c->kind == K_PLAYLISTS || c->kind == K_PLTRACKS || c->kind == K_BOOKS
           || c->kind == K_QUEUE || c->recent
           || (c->kind == K_TRACKS && c->nfilt && c->filt_tag[0] == tag_genre);
}
static bool tall_rows(const struct column *c) { return c->two || thumbs_in(c); }
static int row_base(const struct column *c) { return tall_rows(c) ? ROW2_H : ROW_H; }
int row_sel(const struct column *c) { return tall_rows(c) ? ROW2_SEL_H : ROW_SEL_H; }

/* the selected height of row k */
int row_sel_k(const struct column *c, int k)
{
    return row_tall(c, k) ? ROW2_SEL_H : row_sel(c);
}

/* Podcasts' In Progress row: the episodes under way, across the shows */
bool ip_row(const struct column *c, int k)
{
    return c->kind == K_SHOWS && k == 0 && c->count && c->items[0].sort < 0;
}
/* In Progress's list: its first two rows' covers are its row's stack */
bool ip_list(const struct column *c)
{
    return c->kind == K_EPISODES && !c->show;
}

/* Recent: the previous queue's row ends on a gap, a rule midway, that
   parts it from the albums; Podcasts: In Progress's, from the shows */
#define PQ_GAP 16
int pq_gap(const struct column *c, int k)
{
    return k == 0 && c->count > 1 && (rc_prev(c, 0) || ip_row(c, 0)) ? PQ_GAP : 0;
}

int row_h(const struct column *c, int k)
{
    if (row_is_header(c, k))
        return c->kind == K_MENU ? MENU_SEP_H : HEADER_H;
    int o = row_open(c, k);
    int base = row_tall(c, k) ? ROW2_H : row_base(c);
    int h = base + (row_sel_k(c, k) - base) * o / 256;
    if (k == c->sel && panel_slider(c, k))
        h += (ROW_EDIT_H - ROW_SEL_H) * edit_p / 256;
    return h + pq_gap(c, k);
}

void select_row(struct column *c, int s)
{
    if (s == c->open_row)
        return;
    int prev_p = tw_lin(&c->open_tw, now_us);
    int from = s == c->close_row ? tw_lin(&c->close_tw, now_us) : 0;
    tw_run(&c->close_tw, prev_p, 0, now_us, T_OPEN);
    tw_run(&c->open_tw, from, 256, now_us, T_OPEN);
    c->close_row = c->open_row;
    c->open_row = s;
    c->sel = s;
}




/* MENU held belongs to the quick screen: a screen that sees it declines
   its own MENU. The other three are the browser's own long presses. */
bool menu_long;
bool play_long, sel_long, ep_press;


/* the wheel's own acceleration: notches this event is worth, more the
   faster it turns; 1 turned slowly */
int wheel_notches(void)
{
#ifdef HAVE_WHEEL_ACCELERATION
    return MAX(1, button_apply_acceleration(button_get_data()));
#else
    return 1;
#endif
}

/* ---------- navigation ---------- */
static void header_base(int d);
/* a level's header; where rows are checked, how many are in the count's
   place */
void header_for(int d)
{
    /* the picker's exit menu shows the header of the level under it */
    if (at_exit(d))
    {
        hdrs[d] = hdrs[d - 1];
        return;
    }
    header_base(d);
    const struct column *c = &cols[d];
    struct header *h = &hdrs[d];
    char buf[48];
    if (c->kind == K_MENU && d && cols[d - 1].kind == K_PLTRACKS && psel.on)
    {
        snprintf(buf, sizeof(buf), "%d selected", psel.n);
        set_header(d, buf, cols[d - 2].items[cols[d - 2].sel].name, "");
    }
    else if (c->kind == K_PLTRACKS && c->count && c->items[0].sort == PT_ADD)
        strlcpy(h->count, "No tracks", sizeof(h->count));
    else if (c->kind == K_PLTRACKS && psel.on)
    {
        if (psel.moving)
            snprintf(h->count, sizeof(h->count), "Moving %d tracks", psel.moving);
        else if (psel.n)
            snprintf(h->count, sizeof(h->count), "%d selected", psel.n);
        else
            strlcpy(h->count, "Nothing selected", sizeof(h->count));
        h->hot = true;
    }
    else if (addt.on && c->kind != K_MENU)
    {
        char cnt[80];
        if (wide_at(d) && art_at(d))       /* beside the cover: no room for the playlist */
        {
            if (addt.n)
                snprintf(cnt, sizeof(cnt), "%d selected", addt.n);
            else
                strlcpy(cnt, "Nothing selected", sizeof(cnt));
        }
        else if (addt.n)
            snprintf(cnt, sizeof(cnt), "%d selected for %s", addt.n, addt.name);
        else
            snprintf(cnt, sizeof(cnt), "Nothing selected for %s", addt.name);
        if (at_pane(d) || c->kind == K_ROOT)
        {
            /* the count alone, on its full-width line */
            h->lines = 0;
            h->sub[0] = '\0';
        }
        strlcpy(h->count, fitted(cnt, fit_len(cnt, F_SUB, hdr_w(d))),
                    sizeof(h->count));
        h->hot = addt.n > 0;
        h->busy = false;
        h->apart = true;
    }
}

/* the levels' headers once the rows checked changed */
void hdr_all(void)
{
    for (int d = 0; d <= depth; d++)
        header_for(d);
}

static void header_base(int d)
{
    struct column *c = &cols[d];
    char count[48];
    const char *noun = c->kind == K_ARTISTS ? "artist" : c->kind == K_ALBUMS ? "album"
                     : c->kind == K_GENRES ? "genre" : "track";
    if (c->kind == K_ROOT)
    {
        struct tagcache_stat *st = tagcache_get_stat();
        if (st && st->ready)
            snprintf(count, sizeof(count), "%d tracks", st->total_entries);
        else
            strlcpy(count, "Database not ready", sizeof(count));
        set_header(d, fonts_missing ? "Fonts missing: UI font" : "All music", "", count);
        hdr_db(d);
        return;
    }
    if (c->kind == K_SETS)
    {
        set_header(d, "", "", "");
        return;
    }
    /* the selection reviewed: what it holds, the count its own line */
    if (c->review)
    {
        snprintf(count, sizeof(count), "%d track%s", c->count, c->count == 1 ? "" : "s");
        set_header(d, "Selection", "", count);
        return;
    }
    /* a menu: the row it is for, its detail or what its list is of */
    if (c->kind == K_MENU)
    {
        const struct column *up = &cols[d - 1];
        const struct item *it = &up->items[up->sel];
        char sb[96];
        /* Rebuild Library's question: what it costs. The play counts,
           ratings and positions live in the database alone, and are
           carried over only from one that can still be read. */
        const char *sub = up->kind != K_PANEL ? row_sub(up, it, sb, sizeof(sb))
                          : tagcache_is_usable() ? "Playback stops. Play counts are kept."
                          : "Playback stops. Play counts are lost.";
        if (!sub || !sub[0])
            sub = up->kind == K_TRACKS || up->kind == K_EPISODES || up->kind == K_PLTRACKS
                  ? hdrs[d - 1].ctx[0] : "";
        strlcpy(count, sub, sizeof(count));
        set_header(d, it->name, count, "");
        return;
    }
    /* the languages: the row that opened them, and how many */
    if (c->kind == K_LANGS)
    {
        snprintf(count, sizeof(count), "%d languages", c->count);
        set_header(d, cols[d - 1].items[cols[d - 1].sel].name, "", count);
        return;
    }
    /* a category: its name is in the title */
    if (c->kind == K_PANEL)
    {
        const char *sub = "";
#if BATTERY_CAPACITY_INC > 0
        if (c->ps->src == battery_rows)     /* the charge, as General's row says it */
            sub = info_value(INFO_BATTERY, count, sizeof(count));
#endif
        set_header(d, titled(d) ? "" : cols[d - 1].items[cols[d - 1].sel].name, "", sub);
        return;
    }
    if (c->kind == K_SOON)
    {
        set_header(d, titled(d) && ui.section == H_SETTINGS ? "" : soon_ctx, "", soon_count);
        if (soon_db)
            hdr_db(d);
        return;
    }
    if (c->kind == K_SHOWS || c->kind == K_EPISODES)
    {
        int unread = 0;
        for (int i = 0; i < c->count; i++)
            unread += c->kind == K_EPISODES && c->items[i].sort == EP_NEW;
        if (c->kind == K_SHOWS)
            snprintf(count, sizeof(count), "%d unplayed", shows_unread);
        else if (unread)
            snprintf(count, sizeof(count), "%d episodes, %d unplayed", c->count, unread);
        else
            snprintf(count, sizeof(count), "%d episode%s", c->count, c->count == 1 ? "" : "s");
        set_header(d, c->kind == K_SHOWS ? "All shows"
                      : titled(d) ? "" : cols[d - 1].items[cols[d - 1].sel].name,
                   "", count);
        if (c->kind == K_SHOWS)
            hdr_db(d);
        return;
    }
    if (c->kind == K_BOOKS)
    {
        int prog = 0;
        for (int i = 0; i < c->count; i++)
            prog += c->items[i].sort == EP_PROG;
        if (prog)
            snprintf(count, sizeof(count), "%d books, %d under way", c->count, prog);
        else
            snprintf(count, sizeof(count), "%d book%s", c->count, c->count == 1 ? "" : "s");
        set_header(d, "All books", "", count);
        hdr_db(d);
        return;
    }
    if (c->kind == K_CHAPTERS)
    {
        int m = MIN(snprintf(count, sizeof(count), "%d chapter%s \xc2\xb7 ", c->count,
                                 c->count == 1 ? "" : "s"), (int)sizeof(count) - 1);
        bool any = false, all = true;
        for (int i = 0; i < c->count; i++)
        {
            any |= c->items[i].sort != EP_NEW;
            all &= c->items[i].sort == EP_DONE;
        }
        left_str(count + m, sizeof(count) - m, all ? EP_DONE : any ? EP_PROG : EP_NEW,
                 book_left(c), true);
        set_header(d, c->title ? c->title : "", c->author ? c->author : "", count);
        return;
    }
    if (c->kind == K_PLAYLISTS && c->pick)
    {
        /* what is added, and to what */
        if (cols[d - 1].kind == K_PLTRACKS && psel.on)
            snprintf(count, sizeof(count), "%d track%s", psel.n, psel.n == 1 ? "" : "s");
        set_header(d, cols[d - 1].kind == K_PLTRACKS && psel.on
                      ? count : cols[d - 1].items[cols[d - 1].sel].name,
                   "Add to Playlist", "");
        return;
    }
    if (c->kind == K_PLAYLISTS || c->kind == K_PLTRACKS)
    {
        const char *what = c->kind == K_PLAYLISTS ? "playlist" : "track";
        /* New Playlist is not one */
        int n = c->count - (c->kind == K_PLAYLISTS && c->count && c->items[0].sort == PL_NEW);
        snprintf(count, sizeof(count), "%d %s%s", n, what, n == 1 ? "" : "s");
        set_header(d, c->kind == K_PLAYLISTS ? "All playlists"
                      : cols[d - 1].items[cols[d - 1].sel].name, "", count);
        return;
    }
    fmt_count(count, sizeof(count), c->count, noun);
    /* how the column was reached, or what it belongs to */
    const struct column *up = &cols[d - 1];
    if (up->kind == K_ROOT)
    {
        if (c->recent)
        {
            /* "recently played" takes two lines of its own: a count of
               the tracks last heard would say nothing more */
            int n = c->count - (c->count && rc_prev(c, 0));
            if (n)
                count[0] = '\0';
            else
                strlcpy(count, "No tracks yet", sizeof(count));
        }
        set_header(d, root_ctx[up->sel], "", count);
        return;
    }
    const struct item *it = &up->items[up->sel];
    const char *sub = "";       /* an album's tracks: its artist */
    if (c->kind == K_TRACKS && up->kind == K_ALBUMS)
    {
        const struct column *art = &cols[d - 2];
        if (it->sub)
            sub = it->sub;
        else if (art->kind == K_ARTISTS)
            sub = art->items[art->sel].name;
    }
    set_header(d, it->name, sub, count);
}

void start_level(int to, const char *what)
{
    scene_capture();
    int from = depth;
    depth = to;
    go(to > from ? TK_IN : TK_OUT, what);
}

void reset_column(struct column *n, int level)
{
    if (plf.c == n)
        plf_stop();
    memset(n, 0, sizeof(*n));
    n->ar = &arenas[level];
    n->open_row = 0;
    tw_set(&n->open_tw, 256);
    n->close_row = -1;
}

/* the loop ends, for the charging screen (charge_go) or after USB
   (usb_back) */
bool quit, usb_back;

/* the interface owns the screen: show() sets it, hide() clears it */
bool shell_up;
static bool live;           /* the loop has the screen; a toast over a core
                               screen holds the core's thread instead */
static bool wait_shown;     /* a wait drawn over the frame: the next one clears it */
bool charge_go;          /* turned off with power in: the charging screen */
long charge_toast_at;    /* tick: power came in, the toast if no host takes it */

/* ---------- audio effects ---------- */
/* The analog volume makes up for the DSP's cuts ahead of its boosts
   (dsp_makeup): down at once, up once the audio already in the buffer, cut
   less, has played (1/4 s while an effect is being set, low latency), so
   neither change is heard louder for a moment */
static struct {
    int to;                 /* tenth dB, where it goes at at */
    unsigned long at;       /* 0: nothing pending */
} mk;

void makeup_to(int cb)
{
    if (cb <= sound_get_dsp_boost())
    {
        mk.at = 0;
        sound_set_dsp_boost(cb);
    }
    else
    {
        mk.to = cb;
        mk.at = NOW_US() + 350000;
    }
}

static void makeup_step(bool now)
{
    if (mk.at && (now || TIME_AFTER(NOW_US(), mk.at)))
    {
        mk.at = 0;
        sound_set_dsp_boost(mk.to);
    }
}

/* The PCM buffer holds seconds already through the DSP: kept to 1/4 s
   while an effect is being set (the Equalizer, Audio Effects, the quick
   screen's), what is chosen is heard as it is chosen */
static void low_latency(bool on)
{
    static bool was;
    if (on != was)
    {
        was = on;
        pcmbuf_set_low_latency(on);
    }
}

void col_place(struct column *c, int s)
{
    c->sel = c->open_row = s;
    c->pos = s * 256;
    tw_set(&c->open_tw, 256);
    c->close_row = -1;
}

/* a column of podcasts or books read again, its selection kept on its
   show, episode, book or chapter wherever that moved; failing that, on
   the same row */
void load_keep(struct column *c)
{
    static char file[MAX_PATH];
    struct item *it = c->count ? &c->items[c->sel] : NULL;
    uint32_t key = it ? it->key : 0;
    int32_t seek = it ? it->seek : 0;
    bool ip = it && it->sort < 0;
    bool by_file = c->kind == K_EPISODES || c->kind == K_CHAPTERS;
    if (it && by_file)
        strlcpy(file, it->file, sizeof(file));  /* the arena is rewritten */
    int s = c->sel;
    load_column(c);
    for (int i = 0; it && i < c->count; i++)
        if (by_file ? !strcmp(c->items[i].file, file)
                      && (c->kind != K_CHAPTERS || c->items[i].seek == seek)
                    : c->items[i].key == key && (c->items[i].sort < 0) == ip)
        {
            s = i;
            break;
        }
    col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
}

/* the podcast columns read again */

/* what row k of an artists', genres' or albums' list stands for, as the
   filters of the list one level down; an album's under an artist, only
   that artist's */
void cat_filters(const struct column *c, int k, struct column *n)
{
    n->filt_tag[0] = c->kind == K_ARTISTS ? tag_virt_canonicalartist
                   : c->kind == K_GENRES ? tag_genre : tag_album;
    n->filt_seek[0] = c->items[k].seek;
    n->nfilt = 1;
    n->gpat = c->kind == K_GENRES ? c->items[k].file : NULL;
    if (c->kind == K_ALBUMS && c->nfilt && c->filt_tag[0] == tag_virt_canonicalartist)
    {
        n->filt_tag[1] = tag_virt_canonicalartist;
        n->filt_seek[1] = c->filt_seek[0];
        n->nfilt = 2;
    }
}


/* ---------- per-frame update ---------- */
bool col_moving(const struct column *c)
{
    return c->pos != c->sel * 256 || tw_moving(&c->open_tw, now_us) || c->close_row >= 0;
}

/* a column chases its target (exponential approach); its rows open and
   close on their tweens, the closed one let go once shut */
static bool col_step(struct column *c, int k)
{
    bool anim = col_moving(c);
    int target = c->sel * 256;
    if (c->pos != target)
    {
        int diff = target - c->pos;
        int s = diff * k / 256;
        if (s == 0) s = diff > 0 ? 1 : -1;
        if (diff > -4 && diff < 4) s = diff;
        c->pos += s;
    }
    if (c->close_row >= 0 && !tw_moving(&c->close_tw, now_us))
        c->close_row = -1;
    return anim;
}

static bool update(unsigned long now)
{
    static unsigned long last;
    int dt = last ? (int)((now - last) / 1000) : 16;
    last = now;
    bool anim = false;
    hero_prefetch(playing_id3());

    if (ui.tk_on)
    {
        if ((int)((now - ui.tk_t0) / 1000) >= tk_total[ui.tkind])
        {
            ui.tk_on = false;
            ui.art_fly = false;    /* the row draws its own thumbnail again */
        }
        anim = true;
    }
    if (edit_p != tw_edit.to)
    {
        edit_p = tw_at(&tw_edit, now);
        anim = true;
    }
    if (vol_shown)
    {
        if (vol_vis() == 0) vol_shown = false;
        anim = true;
    }
    if (ui.seek_on && !ui.seek_hold && now - ui.seek_t0 > T_SEEK_IDLE * 1000ul)
        seek_apply();

    int k = clampi(dt * 256 / (SCROLL_TAU + dt), 1, 256);
    for (int i = 0; i <= depth; i++)
        anim |= col_step(&cols[i], k);
    if (ui.home_on)
        anim |= col_step(&hcol, k);
    if (ui.q_open)
        anim |= col_step(&qcol, k);
    if (qm_p != (ui.qm_open ? 256 : 0))
    {
        int t = clampi((int)((now - qm_t0) / 1000) * 256 / T_LEVEL, 0, 256);
        qm_p = lerp(qm_from, ui.qm_open ? 256 : 0, t);
        anim = true;
    }
    if (qm_p)
        anim |= col_step(&qmcol, k);
    return anim;
}


/* ---------- setup ---------- */

/* the database being built, as the panels and the header bar show it */
bool db_updating;    /* an update scan runs: empty panels say so */
int db_checked;      /* its files so far */
int db_regens;       /* times a scan's changes had the lists redone */
int db_gen_seen;     /* the database's changes the lists took in */
/* General's Update Library was pressed, the scan count then: its end is
   told in a toast */
bool lib_asked;
int lib_scans;

/* a scan added or removed files (renamed over USB, say): every list
   kept of the database is redone, the panels walk again and the grid
   draws a new bag. Deletions leave the entry count alone, so the walks'
   memory cannot tell by itself. */
static bool db_gen_watch(void)
{
    static long due;
    if (!TIME_AFTER(current_tick, due))
        return false;
    due = current_tick + HZ / 2;
    struct tagcache_stat *st = tagcache_get_stat();
    /* the empty panels follow the scan */
    bool was = db_updating;
    int checked = db_checked;
    db_updating = st && st->updating;
    db_checked = db_updating ? st->processed_entries : 0;
    /* General's Update Library row counts along */
    bool moved = (ui.home_on || cols[depth].kind == K_PANEL)
                 && (db_updating != was || db_checked != checked);
    if (lib_asked && st && st->scans != lib_scans && !st->updating)
    {
        char d[40] = "Nothing new";
        if (st->scan_new && st->scan_changed)
            snprintf(d, sizeof(d), "%d added, %d changed", st->scan_new,
                         st->scan_changed);
        else if (st->scan_new || st->scan_changed)
            snprintf(d, sizeof(d), "%d %s", st->scan_new + st->scan_changed,
                         st->scan_new ? "added" : "changed");
        toast_show(TK_DONE, TI_KIND, "Library updated", d);
        lib_asked = false;
        moved = true;
    }
    /* the core bumps the generation once its RAM copy is back, or
       could not come back: the lists read from disk then */
    if (!st || !st->ready || st->generation == db_gen_seen || !disk_up())
        return moved;
    db_gen_seen = st->generation;
    db_regens++;
    fw_forget();
    hg_bag_want = HGB_ASKED;
    home_scan();
    return true;
}

/* ---------- in and out ---------- */
/* with the covers' decode scratch, the full-size cache's and an artist's
   covers ahead */
#define SHELL_MEM   ((2u << 20) - (80u << 10) + ART_SCRATCH \
                     + ALBUM_AHEAD * ART_PX * sizeof(fb_data))
static char shell_mem[SHELL_MEM + PLTRACKS_MEM] __attribute__((aligned(16)));

/* once: the memory shared out, the fonts loaded */
static void setup(void)
{
    char *buf = shell_mem;
    size_t size = SHELL_MEM;
    art_carve(&buf, &size);
    /* level 1 holds the long lists (all artists / albums), level 0 the
       podcasts' shows, level 4 only a menu, which keeps nothing there, or
       Add to Playlist's playlists in its place; the queue gets an eighth */
    size_t share[MAX_LEVELS] = { size / 16, size * 9 / 32 + PLTRACKS_MEM, size / 4,
                                 size / 4, size / 32 };
    for (int i = 0; i < MAX_LEVELS; i++)
    {
        arenas[i].base = buf;
        arenas[i].size = share[i] & ~(size_t)15;
        buf += arenas[i].size;
    }
    qarena.base = buf;
    qarena.size = (size / 8 - 64) & ~(size_t)15;

    load_fonts();
    ring_init();
    pcat_names();
    panels_restore();
    np_setup();
    rg_keep_noclip();
}

/* home, from an empty scene: its rows walk in the way they come back from
   a section. At the start, and after USB, the library maybe changed. */
static void open_home(void)
{
    depth = 0;
    /* what was over home, or under it, when the core took the screen is
       gone with its lists: a view left up kept the buttons under home,
       and the keyboard came back over it with its answer still owed to
       a level that is no more */
    ui.np_open = ui.q_open = ui.qs_open = ui.editing = false;
    ui.view = V_NONE;
    ui.view_push = ui.np_quick = false;
    seek_cancel();
    /* a button held as it was taken was let go on the core's screen */
    menu_long = play_long = sel_long = ep_press = false;
    lift.c = NULL;
    qm_reset();
    edit_p = 0;
    tw_set(&tw_edit, 0);
    reset_column(&cols[0], 0);
    reset_column(&hcol, 0);
    home_scan();
    ui.home_on = true;
    home_refresh();
    n_a = 0;
    go(TK_HOME_BACK, "open");
}

/* the whole screen, drawn straight into */
static void screen_take(void)
{
    viewport_set_defaults(&vp_full, SCREEN_MAIN);
    vp_full.x = vp_full.y = 0;
    vp_full.width = LCD_WIDTH;
    vp_full.height = LCD_HEIGHT;
    vp_full.font = FONT_UI;
    vp_clip = vp_full;
    lcd_set_viewport(&vp_full);
    fb = vp_full.buffer->fb_ptr;
    fb_stride = vp_full.buffer->stride;
}

/* the screen taken from the theme, and the covers coming again */
static void show(void)
{
    pal_apply();
    viewportmanager_theme_enable(SCREEN_MAIN, false, NULL);
    screen_take();
    art_start();
}

/* the boot screen is up: the core's waits until the interface draw under
   its logo */
static bool boot_up;

void shell_boot(void)
{
    boot_up = true;
    pal_apply();
    screen_take();
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    paint_mask(BOOT_LOGO_X, BOOT_LOGO_Y, BOOT_LOGO_W, BOOT_LOGO_H, boot_logo,
               C_ACCENT, 256);
    lcd_update();
    /* the interface's fonts, while there is room for them: a commit left
       for this boot borrows all of the free memory until it ends, and
       they are what its status is written in. setup() finds them loaded */
    load_fonts();
}

static void hide(void)
{
    toast_clear();
    art_exit();
    lcd_set_viewport(NULL);
    viewportmanager_theme_undo(SCREEN_MAIN, true);
}

/* the battery: a warning at 10 %, again at 5 %; charging, or a level
   back over 15 %, starts over */
static int batt_warned = 100;
static bool batt_watch(void)
{
    int lvl = battery_level();
    if (lvl < 0)
        return false;
    if (charger_inserted() || lvl > 15)
    {
        batt_warned = 100;
        return false;
    }
    int step = lvl <= 5 ? 5 : lvl <= 10 ? 10 : 100;
    if (step >= batt_warned)
        return false;
    batt_warned = step;
    char d[48];
    snprintf(d, sizeof(d), step == 5 ? "%d%% left · Connect to charge" : "%d%% left", lvl);
    toast_show(TK_WARN, TI_BATTERY, "Battery low", d);
    return true;
}

#if BATTERY_CAPACITY_INC > 0
/* Battery's header, its charge and time left, written again when they
   change: a capacity stepped moves the time left within a few seconds */
static bool batt_hdr_watch(void)
{
    static char seen[40];
    char now[40];
    const struct column *c = &cols[depth];
    if (ui.home_on || c->kind != K_PANEL || c->ps->src != battery_rows)
    {
        seen[0] = '\0';
        return false;
    }
    info_value(INFO_BATTERY, now, sizeof(now));
    if (!strcmp(now, seen))
        return false;
    bool first = !seen[0];
    strlcpy(seen, now, sizeof(seen));
    if (first)
        return false;       /* header_for wrote it on the way in */
    header_for(depth);
    return true;
}
#endif

/* the database at work, ten times a second while a header shows it
   (Music's, the shows', the books'): its bar, and the header again once
   it starts or ends. A list it kept from opening opens once it is done. */
static unsigned long db_seen_us;
static bool db_watch(unsigned long now)
{
    if (ui.home_on || now - db_seen_us < 100000)
        return false;
    db_seen_us = now;
    bool changed = false;
    if (db_cols_wait && !db_blocked())
    {
        /* the columns that waited out the indexer fill in */
        db_cols_wait = false;
        for (int i = 0; i <= depth; i++)
            if (cols[i].stale)
            {
                /* a playlist waited for its titles, not for its rows:
                   they stay, and the selection with them */
                if (cols[i].kind == K_PLTRACKS)
                {
                    cols[i].stale = false;
                    pl_name_late(&cols[i]);
                }
                else
                {
                    load_column(&cols[i]);
                    col_place(&cols[i], 0);
                }
                header_for(i);
                changed = true;
            }
    }
    if (soon_db && depth == 0 && cols[0].kind == K_SOON
        && !section_waits(ui.section) && (soon_ram || !db_pending()))
    {
        reset_column(&cols[0], 0);
        section_list(&cols[0], ui.section);
        header_for(0);
        changed = true;
    }
    int w = db_wait();
    for (int i = 0; i <= depth; i++)
    {
        int k = cols[i].kind;
        if (k != K_ROOT && k != K_SHOWS && k != K_BOOKS && !(k == K_SOON && soon_db))
            continue;
        if (hdrs[i].busy != (w != -1))
            header_for(i);
        else if (!hdrs[i].busy || (w == hdrs[i].wait && w != BAR_UNKNOWN))
            continue;
        hdrs[i].wait = w;
        changed = true;
    }
    return changed;
}

/* power in with no host to take the iPod over: a toast once it settles */
static bool charge_watch(void)
{
    if (!charge_toast_at || TIME_BEFORE(current_tick, charge_toast_at))
        return false;
    charge_toast_at = 0;
    int lvl = battery_level();
    if (!charger_inserted() || lvl < 0)
        return false;
    char d[8];
    snprintf(d, sizeof(d), "%d%%", lvl);
    toast_show(TK_INFO, TI_CHARGING, "Charging", d);
    return true;
}

/* a stall the loop came out of (stall.h): its record to panic.txt now, a
   power-off would lose it */
static void stall_save(void)
{
    int s = stall_over();
    if (!s)
        return;
    char found[48];
    snprintf(found, sizeof(found), "a stall of %d s, over at", s);
    panic_record_save(found);
}

static void run(void)
{
    bool dirty = true;
    unsigned long np_drawn = 0;     /* Now Playing's last frame */
    unsigned long art_seen = 0;
    long last_min = -1;
    long live_due = current_tick + 10 * HZ;   /* the podcast rows' minutes */
    bool q_more = false;                /* Up next has rows still to read */
    bool marks_more = false;            /* marks have writes still owed */
    /* what the views' last pass asked of this one (VS_*): kept across
       the screens that take the loop away, USB and the charge */
    static unsigned vs;
    unsigned long t_end = NOW_US();     /* end of the previous loop's work */
    bool ui_up = false;
#ifdef HAS_BUTTON_HOLD
    bool hold_was = button_hold();
#endif
    live = true;
    while (!quit)
    {
        bool anim = ui.tk_on || vol_shown || edit_p != (ui.editing ? 256 : 0)
                    || view_moving(NOW_US()) || (vs & VS_BUSY)
                    || light_easing()
                    || ui.seek_on || mk.at
                    || (ui.q_open && col_moving(&qcol)) || qm_p != (ui.qm_open ? 256 : 0)
                    || (qm_p && col_moving(&qmcol)) || art_fading()
                    || toast_moving(NOW_US());
        for (int i = 0; i <= depth; i++)
            anim |= col_moving(&cols[i]);
        if (ui.home_on)
            anim |= col_moving(&hcol);
        anim |= hg_step(ui.home_on && !ui.tk_on && hcol.count
                        && home_ent[hcol.sel] == H_MUSIC
                        && is_backlight_on(true), &dirty);
        boost(&ui_up, anim);
        if (!anim)
            session_end();      /* idle: the next movement is a new animation */
        /* while the art loader works, look for what it brings in often */
        long tmo = art_idle ? HZ / 2 : HZ / 25;
        if (ui.np_open && !ui.tk_on)
            tmo = MIN(tmo, HZ / 4);     /* the elapsed time redraws at 4 Hz */
        if (vs & VS_CLOSE)
            tmo = 1;            /* the thumb on the wheel: follow it closely */
        if (plf.on || q_more || marks_more)
            tmo = 1;            /* a playlist's tracks, Up next's, being named */
        if (hg_showing())
            tmo = MIN(tmo, HZ / 25);    /* the drift: subpixel edges at 25 Hz */
        if (sw_busy())
            tmo = MIN(tmo, HZ / 25);    /* the panels' walk under way */
        if (!anim)              /* up again when it starts fading out */
            tmo = toast_tmo(tmo, NOW_US());
        long scr_ms = scr_next(NOW_US());
        if (scr_ms >= 0 && !anim)   /* the scrolling text's next step */
            tmo = clampi(scr_ms * HZ / 1000 + 1, 1, tmo);
        /* the fonts found no room (a database commit at boot borrows all
           free memory): tried again every few seconds */
        static long fonts_retry;
        if (fonts_missing && TIME_AFTER(current_tick, fonts_retry))
        {
            fonts_retry = current_tick + 5 * HZ;
            load_fonts();
            if (!fonts_missing)
                dirty = true;
        }
        long b = anim ? button_get(false) : button_get_w_tmo(tmo);
        unsigned long t_in = NOW_US();
        if (b != BUTTON_NONE)
        {
            ui_input_us = t_in;
            if (!IS_SYSEVENT(b))
                disk_for_user();
        }
#ifdef HAS_BUTTON_HOLD
        /* the switch let go comes before the first press */
        bool hold = button_hold();
        if (hold_was && !hold)
            disk_for_user();
        hold_was = hold;
#endif
        wd_pass_begin();
        long wd_b = 0;
        while (b != BUTTON_NONE)
        {
            wd_b = b;
            /* a button other than the wheel, which is the volume there,
               finds the launch done: the queue it skips in or leaves,
               the core's track on Now Playing */
            if (!IS_SYSEVENT(b) && !(b & (BUTTON_SCROLL_FWD | BUTTON_SCROLL_BACK)))
            {
                launch_run();
                if (launch_ran())
                    launch_cancel();
            }
            handle(b);
            dirty = true;
            b = button_get(false);
        }
        unsigned long t_hd = NOW_US();
        if (quit)
            break;
        stall_save();
        dirty |= plf_step(8000);
        int qs = queue_step(5000);
        dirty |= (qs & QS_NAMED) != 0;
        q_more = (qs & QS_MORE) != 0;
        dirty |= queue_follow_step();
        marks_more = ep_marks_step();
        dirty |= upd_later_taken();
        makeup_step(false);
        low_latency(effects_shown());
#ifdef HAVE_WHEEL_POSITION
        seek_wheel();
#endif
        seek_wind();
        dirty |= light_step(NOW_US());
        vs = views_step();
        dirty |= (vs & VS_DIRTY) != 0;
        if (!anim && !ui.tk_on)
        {
            unsigned long ww = NOW_US();
            dirty |= home_watch();
            dirty |= db_gen_watch();
            wd_watch("home", &ww);
            if (pod_watch())
                dirty = true;
            wd_watch("podcasts", &ww);
            if (book_watch())
                dirty = true;
            wd_watch("books", &ww);
            if (TIME_AFTER(current_tick, live_due))
            {
                live_due = current_tick + 10 * HZ;
                dirty |= pod_live();
                dirty |= book_live();
                wd_watch("live rows", &ww);
            }
            dirty |= batt_watch();
#if BATTERY_CAPACITY_INC > 0
            dirty |= batt_hdr_watch();
#endif
            dirty |= db_watch(NOW_US());
            wd_watch("db", &ww);
            dirty |= charge_watch();
            dirty |= sw_step();
            wd_watch("scans", &ww);
        }
        if (snd_expired())
        {
            snd_drop();         /* a build no play followed */
            ui.art_hold = false;
            art_poke();         /* the hero's decode waited on the start */
        }
        dirty |= launch_noticed();     /* the covers' thread ran it */
        dirty |= launch_fail();
        if (recent_stale && !launch_waiting())
        {
            recent_stale = false;
            recent_sync();
            dirty = true;
        }
        dirty |= pend_watch();
        if (snd_armed() && !launch_waiting()    /* what it replaces still plays */
            && mixer_channel_status(PCM_MIXER_CHAN_PLAYBACK) == CHANNEL_PLAYING)
        {
            snd_heard();
            ui.art_hold = false;
            art_poke();         /* the hero's decode waited on the start */
        }
        dirty |= wait_shown;    /* a wait left over the frame goes */
        wait_shown = false;

        unsigned long t_up = NOW_US();
        now_us = t_up;
        /* the screen moving holds the decodes back, a cover fading in does not */
        bool moving = update(t_up);
        if (moving || ui.tk_on)
            ui_move_us = t_up;
        anim = moving || hg_moving()
               || art_fading() || toast_moving(t_up) || view_moving(t_up)
               || ui.seek_on       /* the playhead follows the wheel or a held key */
               || (vs & VS_ANIM)   /* a held button fills its mark */
               || light_easing();  /* brightness glides between frames too */
        if (art_arrival != art_seen)
        {
            art_seen = art_arrival;
            /* a fade of its own, not the tail of what the user started */
            if (!session_on() && !strcmp(pending_what, "idle"))
                session_mark("cover in");
            anim = true;
        }
        /* up before this frame: a cover that just came in starts a fade
           the top of the loop did not know about */
        if (anim)
            boost(&ui_up, true);
        unsigned long t_clk = NOW_US();
        struct tm *tm = get_time();
        if (tm && tm->tm_min != last_min)
        {
            last_min = tm->tm_min;
            pal_apply();    /* auto turning */
            dirty = true;
        }
        if (ui.np_open && !ui.tk_on && t_up - np_drawn >= 250000)
            dirty = true;       /* elapsed time moves */
        if (addt.stale)
        {
            addt.stale = false;
            dirty = true;       /* Add Tracks: a row's count still to read */
        }
        /* the scrolling text steps on its own, but not under a toast */
        scr_ms = scr_next(t_up);
        if (scr_ms == 0 && toast_up())
            dirty = true;

        unsigned long t0 = NOW_US();
        seg_cur.outside = t_in - t_end;
        seg_cur.input = t_up - t_in;
        seg_cur.update = t_clk - t_up;
        seg_cur.clock = t0 - t_clk;
        unsigned long t2 = 0;
        if (anim || dirty)
        {
#ifdef HAVE_THREAD_CPU_TIME
            cpu_frame_start();
#endif
            draw_frame();
            toast_frame(NOW_US());
#ifdef HAVE_THREAD_CPU_TIME
            lcd_cpu_begin();
#endif
            unsigned long t1 = NOW_US();
            lcd_update();
            t2 = NOW_US();
#ifdef HAVE_THREAD_CPU_TIME
            lcd_cpu_end(t2 - t1);
#endif
            if (anim)
                session_frame(t0, t1 - t0);
            else
                session_end();
#ifdef HAVE_THREAD_CPU_TIME
            lcd_cpu_roll();
#endif
            seg_prev.draw = t1 - t0;
            seg_prev.lcd = t2 - t1;
            art_prev = us_art;
            dec_prev = art_decoding;
            dirty = false;
            if (ui.np_open && !ui.tk_on)
                np_drawn = t0;
            /* no blind sleep here: Now Playing's pace lives in the button
               wait's timeout, so a wheel notch or a key wakes the loop at
               once — the old sleep gated every input on NP at 4 Hz, and
               notches gathered into one late, bunched event */
            yield();        /* threads are cooperative: let playback run */
        }
        else
        {
            session_end();
            seg_prev.draw = seg_prev.lcd = 0;
            if (scr_ms == 0)
                scr_step(t0);
        }
        /* a launch the covers' thread could not take runs once the
           transition is over: it is synchronous and would freeze it */
        if (!ui.tk_on && launch_asked())
        {
            launch_run();
            dirty = true;
        }
        if (!ui.tk_on && resume_pending)
        {
            struct system_status *gs = &global_status;
            resume_pending = false;
            resume_find();          /* the disk, kept out of the press */
            if (!resume_ok)
                play_failed(true);
            else
            {
                if (!snd_armed()
                    && mixer_channel_status(PCM_MIXER_CHAN_PLAYBACK) != CHANNEL_PLAYING)
                    snd_start('r');
                playlist_resume_track(gs->resume_index, gs->resume_crc32,
                                          gs->resume_elapsed, gs->resume_offset);
            }
            if (ui.home_on && !ui.np_open)
                home_refresh();     /* Resume is Now Playing now */
        }
        /* a long PLAY with nothing loaded: Now Playing opened empty; the
           resume's track and cover are read once the slide is over */
        if (!ui.tk_on && resume_scan)
        {
            resume_scan = false;
            if (!playing_id3() && !resume_pending)
                resume_find();
        }
        t_end = NOW_US();
        seg_prev.after = t2 ? t_end - t2 : 0;
        if (t_end - t_in > WD_US)
            wd_note(t_end - t_in, t_hd - t_in, wd_b, ui.view, ui.np_open, ui.tk_on);
    }
    session_end();
    boost(&ui_up, false);
    low_latency(false);
    makeup_step(true);
    live = false;
}

/* ---------- the core's splashes, as toasts ---------- */
/* The core's messages by what they ask of the user (its lang IDs). One
   given by its ID is found by it; one composed ("%s %s") by its start. */
static const struct { short id; char kind; } toast_kinds[] = {
    { LANG_CANCEL, TK_CANCEL },
    { LANG_TIMEOUT, TK_CANCEL },
    { LANG_WARNING_BATTERY_EMPTY, TK_EMPTY },
    { LANG_SETTINGS_SAVED, TK_DONE },
    { LANG_RESET_DONE_CLEAR, TK_DONE },
    { LANG_MARKED_PLAYED, TK_DONE },
    { LANG_MARKED_UNPLAYED, TK_DONE },
    { LANG_BOOKMARK_CREATE_SUCCESS, TK_DONE },
    { LANG_SETTINGS_LOADED, TK_DONE },
    { LANG_LANGUAGE_LOADED, TK_DONE },
    { LANG_KEYBOARD_LOADED, TK_DONE },
    { LANG_QUEUE_LAST, TK_DONE },
    { LANG_PLEASE_REBOOT, TK_WARN },
    { LANG_WARNING_BATTERY_LOW, TK_WARN },
    { LANG_DISK_FULL, TK_WARN },
    { LANG_COLOR_UNACCEPTABLE, TK_WARN },
    { LANG_PLUGIN_WRONG_VERSION, TK_WARN },
    { LANG_PLUGIN_WRONG_MODEL, TK_WARN },
    { LANG_REC_DIR_NOT_WRITABLE, TK_WARN },
    { LANG_FAILED, TK_ERROR },
    { LANG_READ_FAILED, TK_ERROR },
    { LANG_PLAYLIST_DIRECTORY_ACCESS_ERROR, TK_ERROR },
    { LANG_PLAYLIST_ACCESS_ERROR, TK_ERROR },
    { LANG_PLAYLIST_CONTROL_ACCESS_ERROR, TK_ERROR },
    { LANG_PLAYLIST_CONTROL_INVALID, TK_ERROR },
    { LANG_PLAYLIST_BUFFER_FULL, TK_ERROR },
    { LANG_PLUGIN_CANT_OPEN, TK_ERROR },
    { LANG_PLUGIN_ERROR, TK_ERROR },
    { LANG_OPEN_PLUGIN_NOT_A_PLUGIN, TK_ERROR },
    { LANG_FILE_NOT_FOUND, TK_ERROR },
    { LANG_FONT_LOAD_ERROR, TK_ERROR },
    { LANG_SHOWDIR_BUFFER_FULL, TK_ERROR },
    { LANG_FILETYPES_FULL, TK_ERROR },
    { LANG_BOOKMARK_CREATE_FAILURE, TK_ERROR },
    { LANG_WAIT, TK_WAIT },
    { LANG_SCANNING_DISK, TK_WAIT },
    { LANG_TAGCACHE_INIT, TK_WAIT },
    { LANG_BUILDING_DATABASE, TK_WAIT },
    { LANG_PLAYLIST_SEARCH_MSG, TK_WAIT },
    { LANG_PLAYLIST_INSERT_COUNT, TK_WAIT },
    { LANG_DB_COMMIT_WAIT, TK_WAIT },
    { LANG_CREATING, TK_WAIT },
};

/* the rest: what stays up while the core works is a wait, else news */
static int toast_kind(long id, const char *s, int ticks)
{
    for (unsigned i = 0; i < ARRAYLEN(toast_kinds); i++)
        if (id == toast_kinds[i].id)
            return toast_kinds[i].kind;
    if (id < 0)
        for (unsigned i = 0; i < ARRAYLEN(toast_kinds); i++)
        {
            const char *p = (const char *)str(toast_kinds[i].id);
            size_t n = strcspn(p, "%");
            if (n >= 4 && !strncmp(s, p, n))
                return toast_kinds[i].kind;
        }
    return ticks ? TK_INFO : TK_WAIT;
}

/* the screen as the core had it, its viewport back after */
static struct viewport *toast_vp(void)
{
    struct viewport *last = lcd_set_viewport(&vp_full);
    use_full();
    return last;
}

/* drawn at once, left up: the core redraws its screen when done */
static void toast_still(const struct toast *t)
{
    struct viewport *last = toast_vp();
    lcd_scroll_stop();
    toast_draw(t, 0, 256);
    int h = toast_h(t) + TOAST_M;
    lcd_update_rect(0, LCD_HEIGHT - h, LCD_WIDTH, h);
    lcd_set_viewport(last);
    wait_shown = true;
}

/* over a core screen: in, held, out, the rows under it given back */
static void toast_block(const struct toast *t)
{
    static fb_data under[TOAST_SPAN * LCD_WIDTH];
    struct viewport *last = toast_vp();
    lcd_scroll_stop();
    int y0 = LCD_HEIGHT - TOAST_SPAN;
    for (int j = 0; j < TOAST_SPAN; j++)
        memcpy(&under[j * LCD_WIDTH], fb + (y0 + j) * fb_stride,
                   LCD_WIDTH * sizeof(fb_data));
    bool up = false;
    struct envelope e = toast_env(t->kind, NOW_US());
    for (;;)
    {
        unsigned long now = NOW_US();
        int dy, vis;
        bool on = toast_at(&e, now, &dy, &vis);
        for (int j = 0; j < TOAST_SPAN; j++)
            memcpy(fb + (y0 + j) * fb_stride, &under[j * LCD_WIDTH],
                       LCD_WIDTH * sizeof(fb_data));
        if (on)
            toast_draw(t, dy, vis);
        lcd_update_rect(0, y0, LCD_WIDTH, TOAST_SPAN);
        if (!on)
            break;
        bool moving = env_moving(&e, now);
        boost(&up, moving);
        if (moving)
            yield();
        else
            sleep(MAX(1, env_due(&e, now) * HZ / 1000));
    }
    boost(&up, false);
    lcd_set_viewport(last);
}

/* the battery empty, the core shutting down: the charging screen's layout */
static void empty_screen(void)
{
    struct viewport *last = toast_vp();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    paint_mask(BATT_X, BATT_Y, ART_BATT_BODY_W, ART_BATT_BODY_H, art_batt_body, C_LINE, 256);
    paint_mask(BATT_X, BATT_Y, ART_BATT_SLIVER_W, ART_BATT_SLIVER_H, art_batt_sliver,
               C_EMPTY, 256);
    static const char sub[] = "Connect your iPod to charge it";
    int f = font_load(big_font_files[font_theme]);
    big_title(f, "Battery empty", 140, C_FG);
    text((LCD_WIDTH - text_w(sub, F_SUB)) / 2, 173, sub, F_SUB, C_MUTED);
    lcd_update();
    if (f >= 0)
        font_unload(f);
    backlight_on();
    lcd_set_viewport(last);
}

bool shell_shutdown(void)
{
    if (!shell_up)
        return false;
    /* the searches the loop keeps open between two passes: the core
       waits for every search to end before it saves anything, and
       these end only if the loop runs. One left open, the wait lasted
       until the power was cut 20 s later, nothing saved. */
    plf_stop();
    sw_stop();
    lcd_scroll_stop();
    backlight_off();
    return true;
}

void shell_flush(void)
{
    ep_marks_flush();
}

/* a wait at boot, under the logo: what the core does, without its step
   count or trailing dots, and how far along when it knows; the commit's
   name in the words of Music's header */
#define BOOT_STATUS_Y   (BOOT_LOGO_Y + BOOT_LOGO_H + 22)
#define BOOT_BAR_W      120
static void boot_status(const char *s, int bar)
{
    char t[64];
    const char *commit = (const char *)str(LANG_TAGCACHE_INIT);
    if (!strncmp(s, commit, strlen(commit)))
        s = "Updating library";
    strlcpy(t, s, sizeof(t));
    for (char *p = t; *p; p++)
        if (*p == '[' || *p == '\n' || !strncmp(p, "...", 3))
        {
            *p = '\0';
            break;
        }
    for (int n = strlen(t); n > 0 && t[n - 1] == ' '; )
        t[--n] = '\0';
    use_full();
    int h = font_h[F_SUB] + 10 + BAR_H;
    fill(0, BOOT_STATUS_Y, LCD_WIDTH, h, C_BG);
    text((LCD_WIDTH - text_w(t, F_SUB)) / 2, BOOT_STATUS_Y, t, F_SUB, C_MUTED);
    if (bar != -1)
        w_bar((LCD_WIDTH - BOOT_BAR_W) / 2, BOOT_STATUS_Y + font_h[F_SUB] + 10,
              BOOT_BAR_W, BAR_H, 0, bar, 256, C_TRACK, C_ACCENT);
    lcd_update_rect(0, BOOT_STATUS_Y, LCD_WIDTH, h);
}

bool shell_splash(int ticks, long id, const char *fmt, va_list ap)
{
    if (!shell_up && boot_up)
    {
        char b[160];
        vsnprintf(b, sizeof(b), fmt, ap);
        boot_status(b, -1);
        if (ticks)
            sleep(ticks);
        return true;
    }
    if (!shell_up)
        return false;
    char buf[160];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    int kind = toast_kind(id, buf, ticks);
    if (kind == TK_CANCEL)
        return true;    /* the screen it goes back to says it */
    if (kind == TK_EMPTY)
    {
        empty_screen();
        return true;
    }
    struct toast t = { .kind = kind, .icon = TI_KIND, .bar = -1 };
    toast_text(&t, buf);
    if (!ticks || kind == TK_WAIT)
        toast_still(&t);
    else if (live)
        toast_show(kind, TI_KIND, t.title, t.detail);
    else
        toast_block(&t);
    return true;
}

bool shell_splash_progress(int current, int total, const char *fmt, va_list ap)
{
    if (!shell_up && !boot_up)
        return false;
    char buf[160];
    vsnprintf(buf, sizeof(buf), fmt, ap);
    if (!shell_up)
    {
        boot_status(buf, total > 0 ? current * 256 / total : BAR_UNKNOWN);
        return true;
    }
    struct toast t = { .kind = TK_WAIT, .icon = TI_KIND,
                       .bar = total > 0 ? current * 256 / total : BAR_UNKNOWN };
    toast_text(&t, buf);
    toast_still(&t);
    return true;
}

void shell_screen(bool now_playing)
{
    if (!shell_up)
    {
        setup();
        show();
        open_home();
        shell_up = true;
    }
    else
        show();
    if (now_playing && audio_status())
        np_toggle(true);
    stall_watch();
    for (;;)
    {
        quit = false;
        run();
        plf_stop();
        sw_stop();
        if (charge_go)
        {
            /* back home from it, as from USB */
            charge_go = false;
            hide();
            charge_screen();
            show();
            open_home();
            continue;
        }
        if (usb_back)
        {
            /* the screen again as on the way in: settings were applied
               anew once unplugged */
            usb_back = false;
            hide();
            show();
            open_home();
        }
    }
}
