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

/* The shows and the books: which episode is played, where a book
   stands, and the two home panels that say so -- kept from the
   database, the playing track and the marks a press leaves. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/art.h"
#include "shell/chrome.h"
#include "shell/loaders.h"
#include "shell/shows.h"
#include "shell/widgets.h"

/* ---------- the shows and the books: what is played, where it stands ---------- */


void ep_write(int idx, bool played)
{
    rb->tagcache_update_numeric(idx, tag_playcount, played);
    rb->tagcache_update_numeric(idx, tag_lastelapsed, 0);
    rb->tagcache_update_numeric(idx, tag_lastoffset, 0);
}

void pod_reload(void)
{
    struct column *c = &cols[depth];
    load_keep(c);
    if (depth > 0 && cols[depth - 1].kind == K_SHOWS)
    {
        load_keep(&cols[depth - 1]);
        header_for(depth - 1);
    }
    if (c->count)
        header_for(depth);
    else if (depth > 0 && ui.np_open)
        depth--;                            /* under the sheet: no flight */
    else if (depth > 0)
        start_level(depth - 1, "back");     /* none left under way */
}

/* Mark Played: played, or unplayed again. The playing one plays on; the
   core leaves it no resume point when it ends. */
void ep_set(int idx, const char *file, bool played)
{
    int m = ep_mark_find(idx);
    if (m < 0)
        m = ep_nmarks++ % EP_MARKS;
    ep_marks[m].idx = idx;
    ep_marks[m].played = played;
    ep_write(idx, played);
    toast_show(TK_DONE, TI_KIND, played ? "Marked as played" : "Marked as unplayed", NULL);
    struct mp3entry *cur = playing_id3();
    if (cur && !rb->strcasecmp(db_rel(cur->path), db_rel(file)))
        rb->tagtree_mark_played(played ? idx : -1);
    tick();
    scans_owed |= OWE_POD;      /* home's panel */
}

/* an episode's menu */
void ep_toggle(void)
{
    struct column *c = &cols[depth];
    if (c->kind != K_EPISODES || c->count == 0)
        return;
    struct item *it = &c->items[c->sel];
    ep_set(it->idx, it->file, it->sort != EP_DONE);
    pod_reload();
}

/* an Up next row's episode: its database entry, -1 when the file is not
   an episode or not in the database; done says whether it counts as
   played. Its rows carry neither, the menu looks them up as it opens. */
int ep_lookup(const char *file, bool *done)
{
    struct tagcache_search tcs;
    struct fwalk w;
    int idx = -1;
    if (!file || !is_episode(file) || !fw_begin(&w, FW_EP, &tcs, NULL))
        return -1;
    const char *rel = db_rel(file);
    while (fw_next(&w))
        if (!rb->strcasecmp(db_rel(tcs_buf), rel))
        {
            struct epinfo e;
            ep_read(&tcs, tcs_buf, playing_id3(), &e);
            *done = e.state == EP_DONE;
            idx = tcs.idx_id;
            break;
        }
    fw_end(&w);
    return idx;
}

/* the playing episode, home's panel's at once, as the walk would find
   it (ep_show's show and key, from the track's tags) */
static void pod_from_id3(const struct mp3entry *id3)
{
    pod.any = pod.in_prog = true;
    pod.left_min = (int)((MAX(0, (long)id3->length - (long)id3->elapsed) + 59999) / 60000);
    rb->strlcpy(pod.path, id3->path, sizeof(pod.path));
    rb->strlcpy(pod.ep, id3->title && id3->title[0] ? id3->title : leaf_name(id3->path),
                sizeof(pod.ep));
    if (id3->album && id3->album[0] && id3->album[0] != '<')
    {
        rb->strlcpy(pod.show, id3->album, sizeof(pod.show));
        pod.key = pod_key(name_key(pod.show), 1);
    }
    else
        pod.key = ep_untagged(id3->path, id3->artist, pod.show, sizeof(pod.show));
}

/* an episode starting, ending or stopping changes what the podcast lists
   and home's panel say: they read the database again. Called while the
   screen is still; music coming and going leaves them be. The walk
   waits out the buffering, up to a minute on device: home's panel takes
   the playing episode at once, and keeps the one stopped or left with
   the minutes it had left; a pause writes them to the boot file, for a
   restart to show. True when the screen changed. */
bool pod_watch(void)
{
    static char last[MAX_PATH];
    static bool was_ep, primed;     /* the start read them already */
    static bool was_paused;
    static long left_ms;            /* the playing episode's, last seen */
    struct mp3entry *cur = playing_id3();
    const char *now = cur ? cur->path : "";
    bool is_ep = cur && is_episode(now);
    bool paused = rb->audio_status() & AUDIO_STATUS_PAUSE;
    if (primed && !rb->strcmp(now, last))
    {
        if (!is_ep)
            return false;
        left_ms = MAX(0, (long)cur->length - (long)cur->elapsed);
        if (paused != was_paused)
        {
            was_paused = paused;
            if (paused && !rb->strcasecmp(db_rel(now), db_rel(pod.path)))
            {
                pod.left_min = (int)((left_ms + 59999) / 60000);
                pp_mark();
            }
        }
        return false;
    }
    was_paused = paused;
    bool changed = false;
    if (was_ep && !rb->strcasecmp(db_rel(last), db_rel(pod.path)))
    {
        pod.in_prog = left_ms > 2000;   /* run out: played */
        pod.left_min = (int)((left_ms + 59999) / 60000);
        changed = true;
    }
    if (is_ep)
    {
        pod_from_id3(cur);
        left_ms = MAX(0, (long)cur->length - (long)cur->elapsed);
        changed = true;
    }
    if (changed)
        pp_mark();
    bool hit = primed && (was_ep || is_ep);
    primed = true;
    was_ep = is_ep;
    rb->strlcpy(last, now, sizeof(last));
    if (hit)
        scans_owed |= OWE_POD;
    return changed && ui.home_on;
}

/* the books' columns read again */
void book_reload(void)
{
    load_keep(&cols[depth]);
    if (depth > 0 && cols[0].kind == K_BOOKS)
    {
        load_keep(&cols[0]);
        header_for(0);
    }
    header_for(depth);
}

/* the playing file's book, home's panel's at once, as the walk would
   find it. The same book's next file takes its time out of the rest;
   another book's rest is the walk's to sum, its file alone until then */
static void bk_from_id3(const struct mp3entry *id3)
{
    long left = MAX(0, (long)id3->length - (long)id3->elapsed);
    uint32_t key = book_of(id3->path, id3_book_tag(id3), bk.title, sizeof(bk.title));
    bk.left_other = key == bk.key ? MAX(0, bk.left_other - left) : 0;
    bk.left_file = left;
    bk.key = key;
    bk.heard = true;
    bk.count = MAX(bk.count, 1);
    rb->strlcpy(bk.path, id3->path, sizeof(bk.path));
}

/* a book's file starting, ending or stopping: bcol follows the book
   playing, and the books' lists read the database again. Called while
   the screen is still. The walk waits out the buffering: home's panel
   takes the playing book at once, keeps the file stopped or left with
   its time left, and a pause writes it to the boot file. True when the
   screen changed. */
bool book_watch(void)
{
    static char last[MAX_PATH];
    static bool was, primed, was_paused;
    static long left_ms;            /* the playing file's, last seen */
    struct mp3entry *cur = playing_id3();
    const char *now = cur ? cur->path : "";
    bool is = cur && is_book_file(now);
    bool paused = rb->audio_status() & AUDIO_STATUS_PAUSE;
    if (primed && !rb->strcmp(now, last))
    {
        if (!is)
            return false;
        left_ms = MAX(0, (long)cur->length - (long)cur->elapsed);
        if (paused != was_paused)
        {
            was_paused = paused;
            if (paused && !rb->strcasecmp(db_rel(now), db_rel(bk.path)))
            {
                bk.left_file = left_ms;
                pp_mark();
            }
        }
        return false;
    }
    was_paused = paused;
    bool changed = false;
    if (was && !rb->strcasecmp(db_rel(last), db_rel(bk.path)))
    {
        bk.left_file = left_ms;
        changed = true;
    }
    if (is)
    {
        bk_from_id3(cur);
        left_ms = bk.left_file;
        changed = true;
    }
    if (changed)
        pp_mark();
    bool hit = primed && (was || is);
    primed = true;
    was = is;
    rb->strlcpy(last, now, sizeof(last));
    if (hit || is)
        scans_owed |= OWE_BOOK;
    return changed && ui.home_on;
}

/* between reads, the playing book's rows follow playback: its chapters'
   states, its time left. True when the screen changed. */
bool book_live(void)
{
    struct mp3entry *cur = playing_id3();
    if (!cur || ui.home_on || ui.section != H_BOOKS || book_live_at(&bcol, cur) < 0)
        return false;
    struct column *c = &cols[depth];
    if (c->kind == K_CHAPTERS && c->show == bcol.show)
    {
        book_live_at(c, cur);
        header_for(depth);
        return true;
    }
    for (int i = 0; c->kind == K_BOOKS && i < c->count; i++)
        if (c->items[i].key == bcol.show)
        {
            c->items[i].len = clamp32(book_left(&bcol));
            c->items[i].sort = EP_PROG;
            return true;
        }
    return false;
}

/* the playing episode's row counts its minutes down, without reading the
   database: its second line moves to a buffer of its own. True when the
   screen changed. */
bool pod_live(void)
{
    static char sub[96];
    struct column *c = &cols[depth];
    struct mp3entry *cur = playing_id3();
    if (!cur || ui.home_on || ui.section != H_PODCASTS || c->kind != K_EPISODES)
        return false;
    const char *path = db_rel(cur->path);
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        if (it->sort != EP_PROG || rb->strcasecmp(db_rel(it->file), path))
            continue;
        it->at = clamp32(cur->elapsed);
        int m = 0;
        const char *dot = rb->strstr(it->sub, "\xc2\xb7 ");     /* In Progress: whose */
        if (dot)
            m = MIN((int)(dot + 3 - it->sub), (int)sizeof(sub) - 1);
        char buf[96];
        rb->strlcpy(buf, it->sub, m + 1);
        rb->snprintf(buf + m, sizeof(buf) - m, "%ld min left",
                     (MAX(0, (long)cur->length - (long)cur->elapsed) + 59999) / 60000);
        if (!rb->strcmp(buf, it->sub))
            return true;        /* the bar moved */
        rb->strlcpy(sub, buf, sizeof(sub));
        it->sub = sub;
        it->sfit_w = -1;
        return true;
    }
    return false;
}
