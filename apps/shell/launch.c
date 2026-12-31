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

/* A press that plays: the queue made and its track started under Now
   Playing's opening, the track shown until the core has it, and the
   track a resume would start. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/art.h"
#include "shell/chrome.h"
#include "shell/input.h"
#include "shell/layout.h"
#include "shell/loaders.h"
#include "shell/playlists.h"
#include "shell/queue.h"
#include "shell/scene.h"
#include "shell/shows.h"
#include "shell/stats.h"
#include "shell/launch.h"

/* a sound start is being timed (stats.h), and until it is heard the
   first buffering has the drive: the covers' decodes wait */
void snd_start(char how)
{
    snd_arm(how);
    ui.art_hold = true;
}

/* a launch a press asked for, run by the covers' thread while Now
   Playing opens over the list (launch_job): stopping what plays waits
   its fade out, 0.4 s, and making the queue writes the disk, behind its
   wake when it is down: 0.5 to 1.1 s of a press with nothing moving,
   measured on device, were it run in the press. Run once the opening
   was over, as it was first, the opening's 430-460 ms came before the
   first sound. */
/* the launch's phase; kind stays the job's data. The loop owns ASKED
   and IDLE; the covers' thread owns SENT -> BUSY -> RAN or FAILED, and
   hands back to ASKED when a database commit is under way. Same
   cross-thread contract as the flags it replaces: single-word writes,
   one owner per transition. */
enum { LP_IDLE, LP_ASKED, LP_SENT, LP_BUSY, LP_RAN, LP_FAILED };
static struct {
    int kind;
    const struct column *c; /* LA_LIST, LA_BOOK: its tracks are the queue */
    bool one;               /* its first file alone: a book of one file */
    int idx;                /* the queue's track to start */
    long el, off;           /* from el ms and byte off; 0, 0: where the
                               core resumes it */
    long ran;               /* the tick it ran at; 0: still to run */
    int phase;              /* LP_*: where it is */
    bool seen;              /* the loop noticed it finished */
} launch;

/* its track, which Now Playing shows from the press on: the queue is not
   made yet and the one it replaces still plays, then the core has no
   tags until it has read the file. Until the playing track is that one. */
struct mp3entry pend_id3;
uint32_t pend_key, pend_show;
bool pend_on;

struct mp3entry *shown_id3(void)
{
    return pend_on ? &pend_id3 : playing_id3();
}

/* the queue a launch plays: a playlist is the file itself, loaded as the
   core loads it, its rows are its tracks; else c's tracks, or its first */
static bool queue_build(int kind, const struct column *c, bool one)
{
    if (kind == LA_PLFILE)
    {
        static char dir[MAX_PATH];
        strlcpy(dir, pl_file, sizeof(dir));
        char *sl = strrchr(dir, '/');
        *sl = '\0';
        return queue_new(dir[0] ? dir : "/", sl + 1) != -1;
    }
    if (queue_new(NULL, NULL) != 0)
        return false;
    for (int i = 0; i < (one ? 1 : c->count); i++)
        if (!rc_prev(c, i))     /* Recent's queue row holds no track of its own */
            playlist_insert_track(NULL, c->items[i].file, PLAYLIST_INSERT_LAST,
                                      false, false);
    playlist_sync(NULL);
    return true;
}

bool launch_waiting(void)
{
    return launch.phase == LP_ASKED || launch.phase == LP_SENT
        || launch.phase == LP_BUSY;
}

void launch_cancel(void)
{
    launch.kind = LA_NONE;
    launch.phase = LP_IDLE;
    pend_on = false;
}

/* the launch asked for: the queue made, its track started. Both are
   synchronous (the fade out, the disk, the core's start: 660 ms seen). */
static void launch_do(void)
{
    if (queue_build(launch.kind, launch.c, launch.one))
    {
        playlist_start(launch.idx, launch.el, launch.off);
        launch.phase = LP_RAN;
    }
    else
        launch.phase = LP_FAILED;
    launch.ran = current_tick | 1;
}

/* the covers' thread runs it, at the interface's priority: at its own
   the opening's frames would pass it over */
bool launch_job(void)
{
    if (launch.phase != LP_SENT)
        return false;
    /* a database commit under way: starting the queue would wait it
       out here while the loop reads buttons too. The loop takes the
       launch back (launch_run), its wait showing the commit's toast */
    if (tagcache_commit_busy())
    {
        launch.phase = LP_ASKED;
        launch.seen = true;
        return false;
    }
    launch.phase = LP_BUSY;
    unsigned long t0 = NOW_US();
    art_urgent(true);
    launch_do();                /* it leaves LP_RAN or LP_FAILED */
    art_urgent(false);
    snd_launch_ms((NOW_US() - t0) / 1000 + 1);
    return true;
}

/* the loop waits for a launch the covers' thread has: nothing reads the
   list's rows or the queue under it. Run here if that thread is gone. */
void launch_settle(void)
{
    if (launch.phase == LP_BUSY && thread_self() == art_tid)
        return;
    while (launch_waiting())
    {
        if (launch.phase == LP_ASKED || art_quit || !art_tid)
        {
            launch_do();    /* handed back, or no thread to wait for */
            break;
        }
        art_poke();
        sleep(1);
    }
}

/* a launch whose queue could not be made: Now Playing closes on it */
bool launch_fail(void)
{
    if (launch.phase != LP_FAILED)
        return false;
    bool reading = launch.kind == LA_PLFILE;
    launch_cancel();
    snd_drop();
    ui.art_hold = false;
    np_toggle(false);
    play_failed(reading);
    return true;
}

/* the launch done on return: ahead of a button that would find the queue
   it replaces, or for want of the covers' thread */
void launch_run(void)
{
    if (launch_waiting())
    {
        if (launch.phase == LP_ASKED)
            launch_do();
        else
            launch_settle();
    }
    launch_fail();
}

/* the launch's track is the playing one, tags read: Now Playing shows
   the core's from here on. Or it never came (a file that would not
   play): the core's too. */
bool pend_watch(void)
{
    if (!pend_on || !launch.ran)
        return false;
    struct mp3entry *id3 = playing_id3();
    if (!(id3 && id3->path[0] && !strcasecmp(db_rel(id3->path), db_rel(pend_id3.path)))
        && !TIME_AFTER(current_tick, launch.ran + 3 * HZ))
        return false;
    launch_cancel();
    return true;
}

static void pend_str(char **dst, const char *s, char **buf, size_t *left)
{
    if (!s || !*left)
        return;
    size_t n = strlcpy(*buf, s, *left) + 1;
    *dst = *buf;
    n = MIN(n, *left);
    *buf += n;
    *left -= n;
}

/* a launch's track as Now Playing shows it: the database's tags when its
   RAM copy finds the file (no disk in the press), else what its row
   shows */
static void pend_set(const struct item *it, bool pltrack, long el)
{
    static const struct { int tag; size_t field; } tags[] = {
        { tag_title, offsetof(struct mp3entry, title) },
        { tag_artist, offsetof(struct mp3entry, artist) },
        { tag_album, offsetof(struct mp3entry, album) },
        { tag_albumartist, offsetof(struct mp3entry, albumartist) },
    };
    struct tagcache_search tcs;
    memset(&pend_id3, 0, sizeof(pend_id3));
    char *buf = pend_id3.id3v2buf;
    size_t left = sizeof(pend_id3.id3v2buf);
    bool ok = tagcache_is_in_ram() && tagcache_find_index(&tcs, it->file);
    if (ok)
    {
        for (unsigned i = 0; i < ARRAYLEN(tags); i++)
            if (entry_tag(&tcs, tags[i].tag, sub_buf, sizeof(sub_buf)))
                pend_str((char **)((char *)&pend_id3 + tags[i].field), sub_buf, &buf, &left);
        pend_id3.length = MAX(0, tagcache_get_numeric(&tcs, tag_length));
        tagcache_search_finish(&tcs);
    }
    else
    {
        pend_str(&pend_id3.title, it->name, &buf, &left);
        if (pltrack)
            pend_str(&pend_id3.artist, it->sub, &buf, &left);
    }
    strlcpy(pend_id3.path, it->file, sizeof(pend_id3.path));
    pend_id3.elapsed = el;
    track_cover(&pend_id3, &pend_key, &pend_show);
    /* a playlist's row has its cover's key, by album or by folder */
    if (!ok && pltrack && it->key)
        pend_key = it->key;
    pend_on = true;
}

/* a press launches a queue: Now Playing opens at once on its track, the
   queue is made and started under its opening (launch_job) */
void launch_ask(int kind, const struct column *c, bool one, const struct item *it,
                int idx, long el, long off)
{
    launch.kind = kind;
    launch.c = c;
    launch.one = one;
    launch.idx = idx;
    launch.el = el;
    launch.off = off;
    launch.ran = 0;
    launch.phase = art_tid && !art_quit && !tagcache_commit_busy()
                 ? LP_SENT : LP_ASKED;
    launch.seen = launch.phase != LP_SENT;
    pend_set(it, kind == LA_PLFILE, el);
    snd_start('l');
    art_poke();
    ui.art_rides = false;      /* the cover flies in, it does not ride */
    ui.art_fly = art_fly_ok();
    scene_capture();
    ui.np_open = true;
    ui.np_quick = false;
    seek_cancel();
    ui.q_open = false;
    qm_reset();
    vol_shown = false;
    go(TK_PLAY, "play");
}

/* chapter k of bcol's book, from where it was left when it is under
   way, else from its start. In the file playing that is a seek;
   otherwise the book becomes the playlist, Now Playing opening over the
   list when anim */
void book_start(int k, bool anim)
{
    const struct item *it = &bcol.items[k];
    struct mp3entry *cur = playing_id3();
    bool in_file = it->seek >= 0;
    long el = (it->sort == EP_PROG ? it->at : 0) + (in_file ? it->seek : 0);
    if (in_file && cur && !strcasecmp(db_rel(cur->path), db_rel(it->file)))
    {
        audio_pre_ff_rewind();
        audio_ff_rewind(el);
        if (anim)
            np_toggle(true);
        return;
    }
    if (in_file && !el)
        el = 1;     /* from its start, not where the core would resume it */
    if (anim)
    {
        launch_ask(LA_BOOK, &bcol, in_file, it, in_file ? 0 : k, el, 0);
        return;
    }
    launch_cancel();
    if (!queue_build(LA_BOOK, &bcol, in_file))
    {
        play_failed(false);
        return;
    }
    playlist_start(in_file ? 0 : k, el, 0);
}

/* SELECT on a book: on with it. The chapter heard last when it is
   under way, else the one after it; from the start once all are
   heard. Playing already: Now Playing. */
void book_resume(void)
{
    struct column *c = &cols[depth];
    const struct item *it = &c->items[c->sel];
    struct mp3entry *cur = playing_id3();
    if (bcol.show == it->key && book_live_at(&bcol, cur) >= 0)
    {
        np_toggle(true);
        return;
    }
    bcol_load(it->key);
    if (!bcol.count)
        return;
    int k = 0;
    if (bcol.items[0].seek >= 0)
    {
        while (k < bcol.count && bcol.items[k].sort != EP_PROG)
            k++;
    }
    else
    {
        int last = -1;
        for (int i = 0; i < bcol.count; i++)
            if (bcol.items[i].idx != INT32_MIN
                && (last < 0 || bcol.items[i].idx > bcol.items[last].idx))
                last = i;
        k = last < 0 ? 0 : bcol.items[last].sort == EP_PROG ? last : last + 1;
    }
    book_start(k < bcol.count ? k : 0, true);
}

/* the loop's questions about a launch */
bool launch_ran(void) { return launch.ran != 0; }
bool launch_asked(void) { return launch.phase == LP_ASKED; }

/* the covers' thread ran it and the loop had not seen: true once */
bool launch_noticed(void)
{
    if (launch.seen || !launch.ran)
        return false;
    launch.seen = true;
    return true;
}

/* ---------- the track a resume would start ---------- */
bool resume_ok;
bool resume_pending, resume_scan;
char resume_path[MAX_PATH];
uint32_t resume_key, resume_show;
struct mp3entry resume_id3;     /* its tags, valid with resume_ok */

/* a resume exists: read already, or saved where resume_find() will
   look. The one definition; the press paths test it without the read */
bool resume_any(void)
{
    return resume_ok || global_status.resume_index >= 0;
}

/* the track a resume would start, for its cover: loading the saved
   playlist does not start playback */
static uint32_t resume_crc = ~0u;
void resume_find(void)
{
    struct system_status *gs = &global_status;
    if (gs->resume_index < 0)
    {
        resume_ok = false;
        return;
    }
    if (resume_ok && gs->resume_crc32 == resume_crc)
        return;
    unsigned long t0 = NOW_US();
    resume_ok = false;
    struct playlist_track_info info;
    bool have = (playlist_amount() > 0 || playlist_resume() != -1)
                && playlist_get_track_info(NULL, gs->resume_index, &info) >= 0;
    unsigned long t1 = NOW_US();
    if (t1 - t0 > resume_us[0])
        resume_us[0] = t1 - t0;
    if (have)
    {
        strlcpy(resume_path, info.filename, sizeof(resume_path));
        resume_key = resume_show = 0;
        memset(&resume_id3, 0, sizeof(resume_id3));
        int fd = open(resume_path, O_RDONLY);
        if (fd >= 0)
        {
            if (get_metadata(&resume_id3, fd, resume_path))
                track_cover(&resume_id3, &resume_key, &resume_show);
            close(fd);
        }
        resume_crc = gs->resume_crc32;
        resume_ok = true;
    }
    if (NOW_US() - t1 > resume_us[1])
        resume_us[1] = NOW_US() - t1;
    home_us[2] = NOW_US() - t0;
}
