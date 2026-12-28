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

/* The scene graph and the frame it draws.

   A screen is a list of nodes with stable identities; a transition
   pairs the nodes of the scene captured before it with those of the
   scene now, and every frame interpolates between the two. A node
   that has no pair fades in or out on its own. The frame walks the
   pairs in order and draws each node's body at its mix. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/launch.h"
#include "shell/addtracks.h"
#include "shell/art.h"
#include "shell/chrome.h"
#include "shell/eq.h"
#include "shell/grid.h"
#include "shell/home.h"
#include "shell/layout.h"
#include "shell/loaders.h"
#include "shell/npdraw.h"
#include "shell/playlists.h"
#include "shell/queue.h"
#include "shell/rows.h"
#include "shell/scene.h"
#include "shell/clock.h"
#include "shell/diskuse.h"
#include "shell/keyboard.h"
#include "shell/legal.h"
#include "shell/usbscreen.h"
#include "shell/stats.h"
#include "shell/trackinfo.h"
#include "shell/widgets.h"

/* ---------- scene graph ---------- */
const char *kind_name(int k)
{
    static const char *const names[ND_KINDS] = {
        "home", "home-panel", "header", "list", "title", "stack", "cover-under", "view",
        "sheet",
        "np-meta", "np-progress", "np-chips", "cover", "queue", "quick", "statusbar",
    };
    return k >= 0 && k < ND_KINDS ? names[k] : "-";
}

struct node sc_a[SCENE_MAX];            /* the scene left */
static struct node sc_b[SCENE_MAX];     /* the scene now */
int n_a;
static int n_b;

const short tk_total[] = { 0, 400, 400, 300, 230, 360, 260, 260,
                                  200, 200, 360, 400, 400, 260, 260,
                                  300, 300 };

/* Add Tracks replaces the playlist wholesale: nothing on the two sides
   names the same thing, so nothing pairs; the status bar alone stays */
static bool tk_unpaired(int id)
{
    return (ui.tkind == TK_ADDT_OPEN || ui.tkind == TK_ADDT_CLOSE)
           && NKIND(id) != ND_SB;
}

enum fxrole { FX_PAIR, FX_IN, FX_OUT };
/* off: the missing end of a one-sided node is synthesized from its own
   rect, projected just past the right edge, instead of a preset constant */
struct fx { short delay, dur, dx, dy; unsigned char fade, stagger, off; };


/* the quick screen, a band over everything, in two pages: Light, Sleep
   and, while there is playback, Audio Effects; then those, two by two:
   the Equalizer, Bass Depth, Ear Fatigue Reduction and Volume Leveling */
#define QS_H        64
#define QS_FX_H     112
static int qs_h(void) { return ui.qs_page ? QS_FX_H : QS_H; }
struct envelope vol_env = { 0, 0, T_VOL_SHOW, T_VOL_FADE };
bool vol_shown;

/* lookup dropped: playback never moved */
void seek_cancel(void)
{
    ui.seek_on = false;
    ui.seek_hold = 0;
}


void go(int kind, const char *what)
{
    ui.tkind = kind;
    ui.tk_t0 = NOW_US();
    ui.tk_on = true;
    if (kind == TK_VIEW_OPEN)
        ui.view_push = ui.view == V_INFO;
    session_end();
    session_mark(what);
}

static struct node *nd(struct node *out, int *n, int id, bool rel)
{
    struct node *p = &out[(*n)++];
    memset(p, 0, sizeof(*p));
    p->id = id;
    p->rel = rel;
    return p;
}

/* where row k of the active list has its thumbnail, as the list is now */
static bool row_thumb(int k, int *x, int *y)
{
    const struct column *c = &cols[depth];
    struct slotpos s = slot(depth, depth);
    int a = clampi(c->pos >> 8, 0, c->count - 1), f = c->pos & 255;
    int ha = row_h(c, a), hb = a + 1 < c->count ? row_h(c, a + 1) : ha;
    int above = 0;
    for (int i = 0; i < a; i++)
        above += row_h(c, i);
    int top = slot_top(&s, above, f, ha, hb, pq_gap(c, a));
    for (int i = a; i < k; i++)
        top += row_h(c, i);
    for (int i = k; i < a; i++)
        top -= row_h(c, i);
    int h = row_h(c, k);
    *x = s.x + TEXT_INSET + SEL_INDENT * row_open(c, k) / 256;
    *y = top + (h - pq_gap(c, k) - THUMB_S
                - (c->kind == K_PLAYLISTS || ip_row(c, k) ? STACK_DH : 0)) / 2;
    return *y > s.top - THUMB_S && *y < LCD_HEIGHT;
}

/* the cover of row k, when the row draws a plain thumbnail: a stack
   flies as a stack (ND_STACK), and New Playlist's plus is no cover */
static bool row_cover_of(const struct column *c, int k, uint32_t *key, uint32_t *ukey)
{
    const struct item *it = &c->items[k];
    if (!thumbs_in(c) || !it->file || c->kind == K_PLAYLISTS
        || rc_prev(c, k) || ip_row(c, k) || (c == lift.c && psel.moving && k == c->sel))
        return false;
    *key = it->key;
    *ukey = 0;
    if (c->kind == K_EPISODES || (c->kind == K_QUEUE && is_episode(it->file)))
    {
        *key = ep_key(it->file);
        *ukey = it->key;
    }
    return true;
}

/* the cover Now Playing shows: the track being launched, the one
   playing, or the one a resume would take up */
static void np_cover(uint32_t *key, uint32_t *ukey, int32_t *seek)
{
    struct mp3entry *id3 = playing_id3();
    *key = 0;
    *ukey = 0;
    /* launching, resuming: the track is not loaded yet, its cover is
       known */
    if (pend_on)
    {
        *key = pend_key;
        *ukey = pend_show;
    }
    else if (id3)
        track_cover(id3, key, ukey);
    else if (resume_ok)
    {
        *key = resume_key;
        *ukey = resume_show;
    }
    *seek = pend_on ? -5 : id3 ? -1 : -2;
}

/* a level with a cover of its own flies that one; everywhere else the
   thumbnail of the selected row stands in for it, as long as it is the
   very same cover: a playlist's track, a genre's, a flat episode */
bool art_fly_ok(void)
{
    const struct column *c = &cols[depth];
    uint32_t key, ukey, nkey, nukey;
    int32_t seek;
    int x, y;
    if (ui.home_on || ui.view || art_at(depth) || !c->count)
        return false;
    np_cover(&nkey, &nukey, &seek);
    return nkey && row_cover_of(c, c->sel, &key, &ukey) && key == nkey && ukey == nukey
           && row_thumb(c->sel, &x, &y);
}

/* a stack's cover: an episode's is keyed by its file, on its show's */
static void stack_cover(struct node *p, bool ep, uint32_t key, const char *file)
{
    p->stack.key = ep ? ep_key(file) : key;
    p->stack.ukey = ep ? key : 0;
    p->stack.file = file;
}

/* the selected playlist's stack, or the covers of a playlist's first two
   rows: the back one first. In Progress's the same, with its list */
static void stack_nodes(struct node *out, int *n)
{
    const struct column *c = &cols[depth];
    int x, y;
    bool ip = ip_row(c, c->sel);
    if ((c->kind == K_PLAYLISTS || ip) && c->count && c->items[c->sel].file
        && row_thumb(c->sel, &x, &y))
    {
        const struct item *it = &c->items[c->sel];
        struct node *p;
        if (it->file2)
        {
            p = nd(out, n, NID(ND_STACK, 1), false);
            p->stack.x = x + STACK_BX;
            p->stack.y = y + STACK_BY;
            p->stack.lines = 256;
            stack_cover(p, ip, it->key2, it->file2);
        }
        p = nd(out, n, NID(ND_STACK, 0), false);
        p->stack.x = x;
        p->stack.y = y;
        p->stack.lines = 256;
        stack_cover(p, ip, it->key, it->file);
    }
    else if (c->kind == K_PLTRACKS || ip_list(c))
    {
        for (int k = MIN(c->count, 2) - 1; k >= 0; k--)
        {
            if (!row_thumb(k, &x, &y))
                continue;
            struct node *p = nd(out, n, NID(ND_STACK, k), false);
            p->stack.x = x;
            p->stack.y = y;
            stack_cover(p, ip_list(c), c->items[k].key, c->items[k].file);
        }
    }
}

/* the current state, as nodes, in drawing order */
static int scene_build(struct node *out)
{
    int n = 0;
    struct node *p;
    bool playing = ui.tk_on && (ui.tkind == TK_PLAY || ui.tkind == TK_UNPLAY);

    /* the keyboard is a screen over anything, Now Playing too; so is a
       track's info opened from Up next */
    if (ui.view == V_KB || (ui.view == V_INFO && ui.np_open))
    {
        /* keyed by the view: a view replacing another (the quick
           screen's Equalizer over Track Info) must not pair with it */
        nd(out, &n, NID(ND_VIEW, ui.view), false)->band.view = ui.view;
        /* the quick screen opens over Track Info as anywhere else */
        if (ui.view == V_INFO && ui.qs_open)
        {
            p = nd(out, &n, NID(ND_QS, 0), false);
            p->band.rely = LCD_HEIGHT - qs_h();
        }
        nd(out, &n, NID(ND_SB, 0), false)->sb.w = LCD_WIDTH;
        return n;
    }
    /* the browser is not part of Now Playing: under the sheet it is
       covered anyway, and starting playback sends it off to the left */
    if (!ui.np_open && ui.home_on)
    {
        p = nd(out, &n, NID(ND_HOME, 0), false);
        p = nd(out, &n, NID(ND_HPANEL, 0), false);
        p = nd(out, &n, NID(ND_TITLE, 0), false);
        p->title.home = true;
        home_label_at(hcol.sel, &p->title.x, &p->title.y);
    }
    else if (!ui.np_open && ui.view)
        nd(out, &n, NID(ND_VIEW, ui.view), false)->band.view = ui.view;
    else if (!ui.np_open)
    {
        p = nd(out, &n, NID(ND_TITLE, 0), false);
        p->title.d = depth;
        p->title.x = title_x(depth);
        p->title.y = TITLE_Y;

        /* the picker's exit menu draws the header of the level under it,
           the one node both scenes share: it stays put as the menu opens */
        int hd = at_exit(depth) ? depth - 1 : depth;
        p = nd(out, &n, NID(ND_HDR, hd), false);
        p->hdr.d = hd;
        p->hdr.x = HOME_X;
        p->hdr.y = hdr_top(hd);
        if (hdrs[hd].apart)
        {
            /* one node on every level: it stays, or moves up and down */
            p = nd(out, &n, NID(ND_HDR, HDR_COUNT), false);
            p->hdr.d = hd;
            p->hdr.x = HOME_X;
            p->hdr.y = count_y(hd);
        }

        for (int i = 0; i <= depth; i++)
        {
            p = nd(out, &n, NID(ND_LIST, i), false);
            p->list.col = i;
            p->list.act = i == depth ? 256 : 0;
            p->list.s = slot(i, depth);
        }
        stack_nodes(out, &n);
    }
    if (ui.np_open && !playing)
    {
        p = nd(out, &n, NID(ND_SHEET, 0), false);
        p->sheet.py = SB_H;
    }
    if (ui.np_open)
    {
        /* on the way out the cover keeps its own id and stops following the
           sheet: unpaired and still, it fades where it sits instead of
           flying to the browser's slot above a sheet that hides everything */
        p = nd(out, &n, NID(ND_ART, ui.art_rides ? 1 : 0), !ui.art_rides);
        p->rect.x = 16; p->rect.y = 8; p->rect.w = 112; p->rect.h = 112;
        np_cover(&p->rect.key, &p->rect.ukey, &p->rect.seek);
    }
    else if (ui.home_on)
    {
        /* Now Playing's panel holds the cover, which flies into the sheet
           when it opens; it slides and fades with the menu's position */
        if (hcol.count && home_ent[0] == H_NP && hcol.pos < 256)
        {
            p = nd(out, &n, NID(ui.art_rides ? ND_BART : ND_ART, 0), false);
            int side = HOME_ART_FILL ? LCD_HEIGHT : ART_S;
            p->rect.x = HOME_ART_FILL ? HPANEL_X + (LCD_WIDTH - HPANEL_X - side) / 2 : HART_X;
            p->rect.y = (HOME_ART_FILL ? 0 : HART_Y) - HP_SLIDE * hcol.pos / 256;
            p->rect.w = p->rect.h = side;
            p->rect.dim = hcol.pos;
            p->rect.panel = true;
            struct mp3entry *id3 = playing_id3();
            if (id3)
                track_cover(id3, &p->rect.key, &p->rect.ukey);
            else
            {
                p->rect.key = resume_key;
                p->rect.ukey = resume_show;
            }
            p->rect.seek = id3 ? -1 : -2;
        }
    }
    else if (!ui.view && art_at(depth))
    {
        p = nd(out, &n, NID(ui.art_rides ? ND_BART : ND_ART, 0), false);
        art_rect(depth, &p->rect.x, &p->rect.y, &p->rect.w, &p->rect.h);
        art_of_level(depth, &p->rect.key, &p->rect.seek, &p->rect.ukey);
    }
    else if (!ui.view && ui.art_fly)
    {
        /* no cover on this level: the selected row's thumbnail is the
           other end of Now Playing's flight */
        int x, y;
        if (row_thumb(cols[depth].sel, &x, &y))
        {
            p = nd(out, &n, NID(ND_ART, 0), false);
            p->rect.x = x;
            p->rect.y = y;
            p->rect.w = p->rect.h = THUMB_S;
            np_cover(&p->rect.key, &p->rect.ukey, &p->rect.seek);
        }
    }
    if (ui.np_open)
    {
        static const short rely[3] = { 8, 132, 172 };
        for (int i = 0; i < 3; i++)
        {
            p = nd(out, &n, NID(ND_NPMETA + i, 0), true);
            p->band.rely = rely[i];
        }
    }
    if (ui.q_open)
    {
        p = nd(out, &n, NID(ND_QUEUE, 0), true);
        p->rect.x = 0;
    }
    if (ui.qs_open)
    {
        p = nd(out, &n, NID(ND_QS, 0), false);
        p->band.rely = LCD_HEIGHT - qs_h();
    }
    p = nd(out, &n, NID(ND_SB, 0), false);
    p->sb.w = ui.np_open || ui.view ? LCD_WIDTH : ui.home_on ? HPANEL_X : sb_width(depth);
    return n;
}

/* how a node that is only in one of the two scenes gets there */
static struct fx fx_for(int id, int role, int kind)
{
    struct fx f = { 0, tk_total[kind], 0, 0, 0, 0, 0 };
    int k = NKIND(id);
    /* a node that lives on one side only fades by default: anything a
       preset forgets would otherwise sit opaque and vanish at the end */
    f.fade = role != FX_PAIR;
    switch (kind)
    {
        case TK_IN:
        case TK_OUT:
            f.dur = T_LEVEL;
            if (k == ND_LIST)
            {
                if (role != FX_PAIR)
                {
                    /* a column stays put and plays its rows one by one,
                       in on the way down, out on the way back up; a slide
                       of the whole block would hide the staircase */
                    if (role == FX_OUT)
                        f.stagger = 10; /* leavers go early and together:
                                           all gone by ~240 ms, before the
                                           returning column has settled */
                    else
                    {
                        f.stagger = 20;
                        f.delay = 60;   /* let the fading column clear the
                                           ground before rows land on it */
                    }
                }
                else if (kind == TK_OUT && (id & 15) < depth)
                {
                    f.delay = 50;           /* the left column leaves last */
                    f.dur = 210;
                }
            }
            else if (k == ND_HDR && role != FX_PAIR)
            {
                /* the header leaves sideways and its replacement comes
                   in from the other side, a little later; in Add Tracks
                   once the count has risen above it */
                bool leaving = role == FX_OUT;
                f.fade = 1;
                f.dx = (kind == TK_IN) == leaving ? -48 : 48;
                f.delay = leaving ? 0 : addt.on && kind == TK_IN ? 160 : 90;
                f.dur = leaving ? 130 : 170;
            }
            else if (k == ND_HDR && (id & 15) == HDR_COUNT)
            {
                /* Add Tracks' count rises first on the way down, once
                   the title has slid off its way, and comes back once
                   the name under it has gone */
                f.delay = kind == TK_IN ? 60 : 110;
                f.dur = 150;
            }
            else if (k == ND_TITLE && kind == TK_OUT && addt.on && depth == 1
                     && addt_deep(2))
                f.delay = 130;      /* back over the count once it is down */
            else if (k == ND_STACK)
            {
                /* the second cover leaves the stack, or reaches it, a
                   row's stagger after the first */
                f.dur = 320;
                f.delay = (id & 15) ? 40 : 0;
            }
            else if (k == ND_ART && role != FX_PAIR)
            {
                /* the cover rides the same lateral flow as the rows: in
                   from past the right edge, out through it, no fade pop */
                f.off = 1;
                f.fade = 0;
                f.dur = 300;
                f.delay = kind == TK_IN ? 100 : 0;
            }
            break;
        case TK_ADDT_OPEN:
        case TK_ADDT_CLOSE:
        {
            /* the picker comes in whole from the right over the playlist,
               which slips a step left, and leaves the way it came; its
               rows and header keep a level's staircase */
            bool picker = (kind == TK_ADDT_OPEN) != (role == FX_OUT);
            f.dur = T_LEVEL;
            f.fade = 1;
            if (!picker)
            {
                f.dx = -32;
                if (role == FX_IN)
                    f.delay = 40;
                break;
            }
            f.dx = 96;
            if (k == ND_LIST)
            {
                if (role == FX_IN)
                {
                    f.stagger = 20;
                    f.delay = 60;
                }
                else
                    f.stagger = 10;
            }
            else if (k == ND_HDR)
            {
                f.dx = 48;
                f.delay = role == FX_IN ? 90 : 0;
                f.dur = role == FX_IN ? 170 : 130;
            }
            break;
        }
        case TK_VIEW_OPEN:
        case TK_VIEW_CLOSE:
            /* a view over a list: the view slides in from the right and
               back out, the list only fades, left as it was seen */
            if (role == FX_PAIR)
                break;
            /* over Now Playing, and Track Info anywhere, a page more: the
               view pushes the screen out to the left, edge to edge, and
               back. Nothing fades: Up next lies over the cover, which
               would show through */
            if (ui.np_open || ui.view_push)
            {
                f.fade = 0;
                f.dur = T_LEVEL;
                /* the view in the foreground (opening, or leaving as it
                   closes) passes through the right edge; everything else,
                   a replaced view included, pushes out to the left */
                bool fore = (role == FX_IN) == (kind == TK_VIEW_OPEN);
                f.dx = k == ND_VIEW && fore ? LCD_WIDTH : -LCD_WIDTH;
                if (k == ND_QS)
                {
                    /* the quick screen only knows its height: it cannot
                       ride the push, it leaves the way it always does */
                    f.dx = 0;
                    f.dy = qs_h() + 8;
                    f.fade = 1;
                }
                break;
            }
            if (k == ND_VIEW)
            {
                f.dx = 48;
                f.delay = kind == TK_VIEW_OPEN ? 60 : 0;
                f.dur = kind == TK_VIEW_OPEN ? 200 : 140;
            }
            else
            {
                f.delay = kind == TK_VIEW_OPEN ? 0 : 60;
                f.dur = kind == TK_VIEW_OPEN ? 120 : 200;
            }
            break;
        case TK_NP_OPEN:
            f.dur = T_NP_STAGE;
            if (k == ND_SHEET)
                f.dy = LCD_HEIGHT - SB_H;
            else if (k == ND_ART)
            {
                if (role == FX_PAIR)
                    f.dur = T_LEVEL;        /* the cover flies to its place */
                else { f.dy = 48; f.fade = 1; }
            }
            else if (k == ND_NPMETA || k == ND_NPPROG || k == ND_NPCHIPS)
            {
                f.delay = k == ND_NPMETA ? 40 : k == ND_NPPROG ? 60 : 80;
                f.dy = 48;
                f.fade = 1;
            }
            break;
        case TK_NP_CLOSE:
            f.dur = T_NP_CLOSE;
            if (k == ND_SHEET)
                f.dy = LCD_HEIGHT - SB_H;
            else if (k == ND_QUEUE)
                f.dx = LCD_WIDTH;
            else if (k == ND_QS)
                f.dy = qs_h() + 8;
            break;
        case TK_QS_OPEN:
        case TK_QS_CLOSE:
            f.dur = T_NP_STAGE;
            if (k == ND_QS)
            {
                f.dy = qs_h() + 8;
                f.fade = 1;
            }
            break;
        case TK_QUEUE_OPEN:
        case TK_QUEUE_CLOSE:
            f.dur = T_QUEUE;
            if (k == ND_QUEUE)
                f.dx = LCD_WIDTH;
            break;
        case TK_PLAY:
            /* the browser leaves to the left, the cover flies into place
               and Now Playing gathers around it */
            f.dur = T_NP_STAGE;
            if (k == ND_HDR)
            {
                f.dur = 130;
                f.dx = -48;
                f.fade = 1;
            }
            else if (k == ND_LIST)
            {
                f.dur = 240;
                f.dx = -LCD_WIDTH;
            }
            else if (k == ND_ART)
            {
                if (role == FX_PAIR)
                    f.dur = T_NP_OPEN;
                else { f.dy = 48; f.fade = 1; }
            }
            else if (k == ND_NPMETA)
            {
                f.delay = 60; f.dur = 220; f.dx = 64; f.fade = 1;
            }
            else if (k == ND_NPPROG)
            {
                f.delay = 120; f.dur = 200; f.dy = 48; f.fade = 1;
            }
            else if (k == ND_NPCHIPS)
            {
                f.delay = 160; f.dur = 200; f.dy = 48; f.fade = 1;
            }
            break;
        case TK_UNPLAY:
            /* the opening flight backwards: Now Playing scatters the way
               it gathered, the cover flies home over a browser that comes
               back from the left; no sheet anywhere */
            f.dur = T_NP_STAGE;
            if (k == ND_HDR)
            {
                f.delay = 90; f.dur = 170; f.dx = -48;
            }
            else if (k == ND_LIST)
            {
                f.delay = 40; f.dur = 260; f.dx = -LCD_WIDTH;
            }
            else if (k == ND_ART && role == FX_PAIR)
                f.dur = T_NP_OPEN;
            else if (k == ND_ART)
                f.dy = 48;
            else if (k == ND_NPMETA)
            {
                f.delay = 40; f.dur = 200; f.dx = 64;
            }
            else if (k == ND_NPPROG)
            {
                f.delay = 20; f.dur = 180; f.dy = 48;
            }
            else if (k == ND_NPCHIPS)
            {
                f.dur = 160; f.dy = 48;
            }
            break;
        case TK_HOME_OPEN:
        case TK_HOME_BACK:
        {
            /* the selected label grows into the section's title while the
               other entries leave to the left one by one and the panel
               moves off to the right; the section's rows come in after.
               Coming back plays it the other way round. */
            bool open = kind == TK_HOME_OPEN;
            f.dur = T_LEVEL;
            if (k == ND_TITLE)
                f.dur = T_MORPH;
            else if (k == ND_HOME)
            {
                f.stagger = HOME_STAGGER;
                f.fade = 0;     /* each row fades on its own step */
                f.delay = open ? 0 : 60;
            }
            else if (k == ND_HPANEL)
            {
                f.dx = 48;
                f.dur = 200;
                f.delay = open ? 0 : 100;
            }
            else if (k == ND_LIST && role != FX_PAIR)
            {
                f.stagger = HOME_STAGGER;
                f.fade = 0;
                f.delay = open ? 60 : 0;
            }
            else if (k == ND_HDR && role != FX_PAIR)
            {
                f.dx = 48;
                f.delay = open ? 120 : 0;
                f.dur = open ? 170 : 130;
            }
            break;
        }
        default:
            break;
    }
    if (f.dur <= 0)
        f.dur = 1;
    return f;
}

/* where a one-sided node comes from, or goes to */
static void node_delta(struct node *n, const struct fx *f)
{
    switch (NKIND(n->id))
    {
        case ND_HDR:
            n->hdr.x += f->dx;
            n->hdr.y += f->dy;
            break;
        case ND_LIST:
            n->list.s.x += f->dx;
            break;
        case ND_TITLE:
            n->title.x += f->dx;
            break;
        case ND_STACK:
            n->stack.x += f->dx;
            break;
        case ND_SHEET:
            n->sheet.py += f->dy;
            break;
        case ND_BART:
        case ND_ART:
        case ND_QUEUE:
            if (f->off)
                n->rect.x = LCD_WIDTH;
            n->rect.x += f->dx;
            n->rect.y += f->dy;
            break;
        case ND_NPMETA:
        case ND_NPPROG:
        case ND_NPCHIPS:
        case ND_QS:
        case ND_HOME:
        case ND_HPANEL:
        case ND_VIEW:
            n->band.relx += f->dx;
            n->band.rely += f->dy;
            break;
        case ND_SB:
            n->sb.w += f->dx;
            break;
        default:
            break;
    }
}

int scene_find(const struct node *s, int n, int id)
{
    for (int i = 0; i < n; i++)
        if (s[i].id == id)
            return i;
    return -1;
}

/* where a node's geometry stands, p of the way from one scene to the next */
static void node_blend(const struct node *fr, struct node *to, int p)
{
    switch (NKIND(to->id))
    {
        case ND_HDR:
            to->hdr.x = lerp(fr->hdr.x, to->hdr.x, p);
            to->hdr.y = lerp(fr->hdr.y, to->hdr.y, p);
            break;
        case ND_LIST:
            to->list.act = lerp(fr->list.act, to->list.act, p);
            to->list.s.x = lerp(fr->list.s.x, to->list.s.x, p);
            to->list.s.w = lerp(fr->list.s.w, to->list.s.w, p);
            to->list.s.top = lerp(fr->list.s.top, to->list.s.top, p);
            to->list.s.focus = lerp(fr->list.s.focus, to->list.s.focus, p);
            to->list.s.anchor = lerp(fr->list.s.anchor, to->list.s.anchor, p);
            to->list.s.fol = lerp(fr->list.s.fol, to->list.s.fol, p);
            to->list.s.pas = lerp(fr->list.s.pas, to->list.s.pas, p);
            break;
        case ND_BART:
        case ND_ART:
        case ND_QUEUE:
            to->rect.x = lerp(fr->rect.x, to->rect.x, p);
            to->rect.y = lerp(fr->rect.y, to->rect.y, p);
            to->rect.w = lerp(fr->rect.w, to->rect.w, p);
            to->rect.h = lerp(fr->rect.h, to->rect.h, p);
            to->rect.dim = lerp(fr->rect.dim, to->rect.dim, p);
            break;
        case ND_NPMETA:
        case ND_NPPROG:
        case ND_NPCHIPS:
        case ND_QS:
        case ND_HOME:
        case ND_HPANEL:
            to->band.relx = lerp(fr->band.relx, to->band.relx, p);
            to->band.rely = lerp(fr->band.rely, to->band.rely, p);
            break;
        case ND_SHEET:
            to->sheet.py = lerp(fr->sheet.py, to->sheet.py, p);
            break;
        case ND_SB:
            to->sb.w = lerp(fr->sb.w, to->sb.w, p);
            break;
        case ND_STACK:
            to->stack.x = lerp(fr->stack.x, to->stack.x, p);
            to->stack.y = lerp(fr->stack.y, to->stack.y, p);
            to->stack.lines = lerp(fr->stack.lines, to->stack.lines, p);
            break;
        case ND_TITLE:
            /* its text and its end, home or a section, stay discrete */
            to->title.x = lerp(fr->title.x, to->title.x, p);
            to->title.y = lerp(fr->title.y, to->title.y, p);
            break;
        default:
            break;
    }
}

/* the origin of a new transition is what is on screen right now: with one
   still running, every node is captured mid-flight; snapping it to its
   resting place would jump the frame and restart clocks that the eye has
   already integrated */
bool cap_held;       /* the scene on screen is already captured */

void scene_capture(void)
{
    static struct node tmp[SCENE_MAX];
    if (cap_held)
        return;
    int nt = scene_build(tmp);
    if (ui.tk_on)
    {
        int ms = (int)((NOW_US() - ui.tk_t0) / 1000);
        for (int i = 0; i < nt; i++)
        {
            int j = scene_find(sc_b, n_b, tmp[i].id);
            if (j < 0)
                continue;       /* not on screen yet: as built */
            int k = tk_unpaired(tmp[i].id) ? -1 : scene_find(sc_a, n_a, tmp[i].id);
            struct fx f = fx_for(tmp[i].id, k >= 0 ? FX_PAIR : FX_IN, ui.tkind);
            int p = ease(clampi((ms - f.delay) * 256 / f.dur, 0, 256));
            struct node from = k >= 0 ? sc_a[k] : sc_b[j];
            if (k < 0)
                node_delta(&from, &f);
            node_blend(&from, &tmp[i], p);
        }
    }
    memcpy(sc_a, tmp, nt * sizeof(tmp[0]));
    n_a = nt;
}

int vol_vis(void)
{
    int in, vis;
    if (!vol_shown)
        return 0;
    env_at(&vol_env, now_us, &in, &vis);
    return vis;
}





/* the track a cover node looks in: the playing or the resume track for NP
   covers, an episode for a show's, NULL for an album's (its tracks are
   searched); false: none */
static bool node_path(const struct node *n, const char **path)
{
    *path = NULL;
    if (n->rect.seek == -4)
    {
        const struct epart *e = ep_art_of(n->rect.key);
        *path = e ? e->path : NULL;
        return e;
    }
    if (n->rect.seek == -3)
    {
        *path = pod_art_path;
        return true;
    }
    if (n->rect.seek == -2)
    {
        *path = resume_path;
        return resume_ok;
    }
    if (n->rect.seek == -5)
    {
        *path = pend_id3.path;
        return pend_on;
    }
    if (n->rect.seek < 0)
    {
        struct mp3entry *id3 = playing_id3();
        if (!id3)
            return false;
        *path = id3->path;
    }
    return true;
}

static int node_how(const struct node *n)
{
    if (n->rect.ukey)
        return AH_EPISODE;
    if (n->rect.seek == -3)
        return AH_SHOW;
    /* the track playing or to resume: a book's is looked for as the
       books' list looks for it, the cache holding one cover per key */
    const char *path;
    if (n->rect.seek < 0 && node_path(n, &path) && path && is_book_file(path))
        return AH_SHOW;
    return AH_SETTING;
}

/* a cover node's pixels */
static void node_art(const struct node *n, struct cover *c)
{
    const char *path;
    if (!node_path(n, &path))
    {
        *c = (struct cover){ .key = n->rect.key, .fade = 256, .none = true };
        return;
    }
    cover_get(n->rect.key, n->rect.ukey, n->rect.seek, path, node_how(n), true, c);
}

/* the full-size cover of a node drawn larger than the cache's covers */
static const fb_data *node_hero(const struct node *n, int w8, int *fade)
{
    const char *path;
    if (w8 <= ART_S * 256 || !node_path(n, &path))
        return NULL;
    /* an episode without a cover: its show's */
    if (n->rect.ukey && art_known_none(n->rect.key))
        return hero_get(n->rect.ukey, n->rect.seek, path, AH_SHOW, fade);
    return hero_get(n->rect.key, n->rect.seek, path, node_how(n), fade);
}

/* the cover between two nodes, its rectangle in 1/256 px and cut above
   y_cut and left of x_cut; with two different albums the second fades in
   over the first.
   The volume ring goes over it while the wheel is in use. On home's panel
   its empty square is the panel's own colour. */
static void draw_art(const struct node *na, const struct node *nb, int mixp,
                     int x8, int y8, int w8, int h8, int a, int x_cut, int y_cut)
{
    int vv = vol_vis();
    int cov = a * (256 - vv / 2) / 256;
    /* on home's panel the cover crosses the other entries' contents:
       its square and note go at their opacity over them */
    bool pan = na->rect.panel && nb->rect.panel;
    unsigned bg = mix(pan ? C_SURFACE : C_BG, C_SURFACE, cov);
    int ia = a * (256 - vv) / 256;          /* the cover gives way to the ring */
    bool two = na->rect.key != nb->rect.key;
    struct cover ca = { 0 }, cb;
    node_art(nb, &cb);
    if (two)
        node_art(na, &ca);
    const fb_data *pa = ca.px, *pb = cb.px;
    int fa = ca.fade, fb = cb.fade;
    bool nonea = two && ca.none, noneb = cb.none;
    /* larger than the cache's covers: the full-size one fades in over the
       scaled-up one, which goes once it is opaque */
    int fh = 0;
    const fb_data *ph = node_hero(nb, w8, &fh);
    if (!two)
        mixp = 256;
    int la = pb || ph ? 256 : 256 - mixp;   /* the first layer, under the second */
    bool solid = ia == 256 && ((pa && fa == 256 && la == 256)
                               || (!pa && ((pb && fb == 256) || (ph && fh == 256))
                                   && mixp == 256));

    int x = x8 >> 8, y = y8 >> 8, w = (x8 + w8 + 255) / 256 - x, h = (y8 + h8 + 255) / 256 - y;
    int top = MAX(y, y_cut), left = MAX(x, x_cut);
    if (y + h <= top || x + w <= left)
        return;
    if (solid)
        ;
    else if (pan)
        fill_a(left, top, x + w - left, y + h - top, C_SURFACE, cov);
    else
        fill(left, top, x + w - left, y + h - top, bg);
    int sx0 = bl_x0, sy0 = bl_y0;
    bl_x0 = MAX(bl_x0, x_cut);
    bl_y0 = MAX(bl_y0, y_cut);
    int aa = ia * la / 256, ab = ia * mixp / 256;
    if (ca.under)
        blit_cover(ca.under, ART_S, ca.ukey, x8, y8, w8, h8, aa * ca.ufade / 256);
    if (pa)
        blit_cover(pa, ART_S, ca.key, x8, y8, w8, h8, aa * fa / 256);
    if (cb.under && (!ph || fh < 256))
        blit_cover(cb.under, ART_S, cb.ukey, x8, y8, w8, h8, ab * cb.ufade / 256);
    if (pb && (!ph || fh < 256))
        blit_cover(pb, ART_S, cb.key, x8, y8, w8, h8, ab * fb / 256);
    if (ph)
        blit_cover(ph, HERO_S, nb->rect.key, x8, y8, w8, h8, ab * fh / 256);
    /* the theme's round corners, but where the cover fills home's panel */
    int rr = ((na->rect.panel ? 0 : met->radius) * (256 - mixp)
              + (nb->rect.panel ? 0 : met->radius) * mixp) / 256;
    if (rr)
        round_out(x, y, w, h, rr, C_BG);
    bl_x0 = sx0;
    bl_y0 = sy0;
    /* no cover at all: the note, on the part in view */
    if (mixp >= 128 ? noneb : nonea)
        draw_note(left, MAX(top, 0), MIN(x + w, LCD_WIDTH) - left, y + h - MAX(top, 0),
                  pan ? C_MUTED : mix(bg, C_MUTED, ia), pan ? ia : 256);
    if (!vv)
        return;
    w_volume(x + w / 2, y + 50, vol_pct(global_status.volume),
             vol_pct(global_settings.volume_limit), bg, vv * a / 256);
}

/* ---------- full frame ---------- */

/* one node, between its state in the scene being left and the one being
   entered; alpha 0..256, st_* drive the staircase of an entering list */
static void draw_node_body(const struct node *a, const struct node *b, int p, int alpha,
                           int st_ms, int st_step)
{
    switch (NKIND(b->id))
    {
        case ND_TITLE:
        {
            if (a->title.home && b->title.home)
                break;          /* home draws its own labels */
            const char *pa, *na, *pb, *nb;
            title_of(a->title.d, &pa, &na);
            title_of(b->title.d, &pb, &nb);
            if (a->title.home || b->title.home)
            {
                /* the entry's label grows into its section's title, or back:
                   the same string in the two fonts, laid on each other, the
                   label's giving way early to the title's */
                int q = a->title.home ? p : 256 - p;    /* 256: the title end */
                int x8 = a->title.x * 256 + (b->title.x - a->title.x) * p;
                int y8 = a->title.y * 256 + (b->title.y - a->title.y) * p;
                text_morph(nb, F_HOME, F_TITLE, x8, y8, q, clampi(q * 3, 0, 256),
                           C_FG, alpha);
                break;
            }
            if (sets_morph)
            {
                /* into a settings category: "Settings" steps left and
                   dims, the category's label grows from its row into the
                   title right behind it */
                int q = b->title.d == 1 ? p : 256 - p;  /* 256: in the category */
                int tx = lerp(HOME_X, HOME_X - TITLE_STEP, q);
                text_a(tx, TITLE_Y, home_names[ui.section], F_TITLE, mix(C_FG, C_MUTED, q),
                       alpha);
                int lx, ly;
                sub_label_at(&lx, &ly);
                int ex = HOME_X - TITLE_STEP + text_w(sub_pre(), F_TITLE);
                int x8 = lx * 256 + (ex - lx) * q, y8 = ly * 256 + (TITLE_Y - ly) * q;
                text_morph(cols[0].items[cols[0].sel].name, F_LISTB, F_TITLE, x8, y8, q,
                           clampi(q * 3, 0, 256),
                           mix(C_ONSEL, C_FG, clampi(q * 2, 0, 256)), alpha);
                break;
            }
            /* the title slides 48 px per level, cross-fading when its
               text changes */
            int tx = lerp(a->title.x, b->title.x, p);
            if (!strcmp(pa, pb) && !strcmp(na, nb))
                draw_title(tx, b->title.d, alpha);
            else
            {
                int fo = clampi(256 - 2 * p, 0, 256), fi = clampi(2 * p - 256, 0, 256);
                if (fo) draw_title(tx, a->title.d, fo * alpha / 256);
                if (fi) draw_title(tx, b->title.d, fi * alpha / 256);
            }
            break;
        }
        case ND_HOME:
            draw_home(lerp(a->band.relx, b->band.relx, p), alpha, st_ms, st_step);
            break;
        case ND_HPANEL:
            draw_hpanel(lerp(a->band.relx, b->band.relx, p), alpha);
            break;
        case ND_HDR:
            if ((b->id & 15) == HDR_COUNT)      /* each level fits it to its width */
                draw_count(p < 128 ? a->hdr.d : b->hdr.d, lerp(a->hdr.x, b->hdr.x, p),
                           lerp(a->hdr.y, b->hdr.y, p), alpha);
            else
                draw_header(b->hdr.d, lerp(a->hdr.x, b->hdr.x, p),
                            lerp(a->hdr.y, b->hdr.y, p), alpha);
            break;
        case ND_LIST:
        {
            /* a column that slides out of the screen, or in from it, keeps
               the vertical geometry of the end where it is on view: the
               deeper level moves the header, and interpolating its layout
               would lift the column as it travels sideways */
            struct slotpos sa = a->list.s, sb = b->list.s;
            bool offa = sa.x + sa.w <= 0, offb = sb.x + sb.w <= 0;
            if (offa != offb)
            {
                const struct slotpos *v = offa ? &sb : &sa;
                sa.top = sb.top = v->top;
                sa.focus = sb.focus = v->focus;
                sa.anchor = sb.anchor = v->anchor;
                sa.fol = sb.fol = v->fol;
            }
            draw_column(&cols[b->list.col], &sa, &sb, p,
                        lerp(a->list.act, b->list.act, p), alpha, st_ms, st_step);
            break;
        }
        case ND_SHEET:
        {
            /* the Now Playing sheet sweeps up over the browser */
            int py = lerp(a->sheet.py, b->sheet.py, p);
            int op = clampi((LCD_HEIGHT - py) * 256 / (LCD_HEIGHT - SB_H), 0, 256);
            /* cubed: the shade clears far faster than the sheet uncovers, so
               what comes back into view is already at full brightness instead
               of crossing the screen as a grey band */
            op = op * op / 256 * op / 256;
            darken(SB_H, py, 32 - 16 * op / 256);
            /* a view's page over Now Playing slides with nothing under the
               sheet: its ground would cover the view on its way out */
            if (!(ui.tk_on && (ui.tkind == TK_VIEW_OPEN || ui.tkind == TK_VIEW_CLOSE)))
                fill(0, py, LCD_WIDTH, LCD_HEIGHT - py, C_BG);
            ui.cur_py = py;
            break;
        }
        case ND_BART:
        case ND_ART:
        {
            /* a pair with one end on the browser and the other on the
               sheet is measured from where the sheet comes to rest:
               riding the sheet while it moves would make the cover
               chase a target and dip on its way */
            int base = a->rel && b->rel ? ui.cur_py : SB_H;
            int ay = (a->rel ? base : 0) + a->rect.y;
            int by = (b->rel ? base : 0) + b->rect.y;
            /* in 1/256 px: a cover that flies or shrinks moves by fractions
               of a pixel, the scaler does not round it to whole ones */
            int x8 = a->rect.x * 256 + (b->rect.x - a->rect.x) * p;
            int y8 = ay * 256 + (by - ay) * p;
            int w8 = a->rect.w * 256 + (b->rect.w - a->rect.w) * p;
            int h8 = a->rect.h * 256 + (b->rect.h - a->rect.h) * p;
            /* the cover on its way out belongs to the sheet: the sheet
               wipes it from the top as it goes down. Carrying it down
               instead moves a solid block 25 px a frame, and the panel
               is still taking the frame before, so it shows the cover
               at several heights at once */
            int cut = a->id == NID(ND_ART, 1) ? ui.cur_py : -LCD_HEIGHT;
            int dim = lerp(a->rect.dim, b->rect.dim, p);
            /* on home the cover stays on the panel, whatever its size */
            int xcut = lerp(a->rect.panel ? HPANEL_X : 0, b->rect.panel ? HPANEL_X : 0, p);
            if ((x8 >> 8) < LCD_WIDTH)
                draw_art(a, b, p, x8, y8, w8, h8, alpha * (256 - dim) / 256, xcut, cut);
            break;
        }
        case ND_NPMETA:
        case ND_NPPROG:
        case ND_NPCHIPS:
        {
            int base = a->rel && b->rel ? ui.cur_py : SB_H;
            int ay = (a->rel ? base : 0) + a->band.rely;
            int by = (b->rel ? base : 0) + b->band.rely;
            int x = lerp(a->band.relx, b->band.relx, p), y = lerp(ay, by, p);
            if (NKIND(b->id) == ND_NPMETA)
                draw_np_meta(x, y, alpha);
            else if (NKIND(b->id) == ND_NPPROG)
                draw_np_prog(x, y, alpha);
            else
                draw_np_chips(x, y, alpha);
            break;
        }
        case ND_QS:
        {
            int y = lerp(a->band.rely, b->band.rely, p);
            int qa = group_begin(y, LCD_HEIGHT - y, alpha);
            draw_qs(y, qa);
            group_end();
            break;
        }
        case ND_VIEW:
            if (b->band.view == V_STORAGE)
                draw_storage(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_INFO)
                draw_info(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_KB)
                draw_kb(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_EQ)
                draw_eq(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_LEGAL)
                draw_legal(lerp(a->band.relx, b->band.relx, p), alpha);
            else
                draw_clock(lerp(a->band.relx, b->band.relx, p), alpha);
            break;
        case ND_QUEUE:
            draw_queue(lerp(a->rect.x, b->rect.x, p), ui.cur_py);
            break;
        case ND_SB:
            draw_statusbar(lerp(a->sb.w, b->sb.w, p));
            break;
        case ND_STACK:
        {
            /* only in flight: at rest the rows draw their own covers */
            int k = b->id & 15;
            if (!(stack_pair >> k & 1))
                break;
            int x = lerp(a->stack.x, b->stack.x, p), y = lerp(a->stack.y, b->stack.y, p);
            /* shed early on the way out of the stack, put on late on the
               way into it */
            int lines = a->stack.lines == b->stack.lines ? b->stack.lines
                      : a->stack.lines > b->stack.lines ? 256 - clampi(2 * p, 0, 256)
                      : clampi(2 * p - 256, 0, 256);
            if (k)
                draw_stack_back(x, y, b->stack.key, b->stack.ukey, b->stack.file, lines,
                                alpha);
            else
                draw_stack_front(x, y, stack_pair & 2, b->stack.key, b->stack.ukey,
                                 b->stack.file, lines, alpha);
            break;
        }
        default:
            break;
    }
}

/* the slowest node of the frame goes to the log: what a frame that came
   late spent its time on */
static void draw_node(const struct node *a, const struct node *b, int p, int alpha,
                      int st_ms, int st_step)
{
    unsigned long t0 = NOW_US();
    draw_node_body(a, b, p, alpha, st_ms, st_step);
    unsigned long dt = NOW_US() - t0;
    if (dt > node_worst_us)
    {
        node_worst_us = dt;
        node_worst_kind = NKIND(b->id);
    }
}

void draw_frame(void)
{
    use_full();
    art_frame_begin();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);   /* clear_display skips in DRMODE_FG */
    ui.cur_py = SB_H;
    us_art = 0;
    node_worst_us = 0;
    node_worst_kind = -1;
    text_max_us = text_sum_us = 0;
    n_b = scene_build(sc_b);
    {
        int ta = scene_find(sc_a, n_a, NID(ND_TITLE, 0));
        int tb = scene_find(sc_b, n_b, NID(ND_TITLE, 0));
        title_morph = ui.tk_on && ta >= 0 && tb >= 0
                      && sc_a[ta].title.home != sc_b[tb].title.home;
        sets_morph = ui.tk_on && ta >= 0 && tb >= 0 && subtitled()
                     && !sc_a[ta].title.home && !sc_b[tb].title.home
                     && sc_a[ta].title.d + sc_b[tb].title.d == 1;
        stack_pair = 0;
        for (int k = 0; ui.tk_on && k < 2; k++)
            if (scene_find(sc_a, n_a, NID(ND_STACK, k)) >= 0
                && scene_find(sc_b, n_b, NID(ND_STACK, k)) >= 0)
                stack_pair |= 1 << k;
    }

    scr_frame_begin();
    int ms = (int)((now_us - ui.tk_t0) / 1000);
    /* the layers are the kinds, in enum nkind's order, during a transition
       as after it. What leaves sits no higher than the lowest node that
       arrives, so it slips under it instead of fading over it */
    int low = ND_KINDS;
    for (int i = 0; ui.tk_on && i < n_b; i++)
        if (scene_find(sc_a, n_a, sc_b[i].id) < 0)
            low = MIN(low, NKIND(sc_b[i].id));
    for (int kind = 0; kind < ND_KINDS; kind++)
    {
        if (!ui.tk_on)
        {
            for (int i = 0; i < n_b; i++)
                if (NKIND(sc_b[i].id) == kind)
                    draw_node(&sc_b[i], &sc_b[i], 256, 256, 0, 0);
            continue;
        }
        for (int i = 0; i < n_a; i++)
        {
            const struct node *a = &sc_a[i];
            if (MIN(NKIND(a->id), low) != kind
                || (!tk_unpaired(a->id) && scene_find(sc_b, n_b, a->id) >= 0))
                continue;
            struct fx f = fx_for(a->id, FX_OUT, ui.tkind);
            struct node out = *a;
            node_delta(&out, &f);
            int p = ease(clampi((ms - f.delay) * 256 / f.dur, 0, 256));
            draw_node(a, &out, p, f.fade ? 256 - p : 256,
                      ms - f.delay, -f.stagger);
        }
        for (int i = 0; i < n_b; i++)
        {
            const struct node *b = &sc_b[i];
            if (NKIND(b->id) != kind)
                continue;
            int j = tk_unpaired(b->id) ? -1 : scene_find(sc_a, n_a, b->id);
            struct fx f = fx_for(b->id, j >= 0 ? FX_PAIR : FX_IN, ui.tkind);
            int p = ease(clampi((ms - f.delay) * 256 / f.dur, 0, 256));
            struct node in = j >= 0 ? sc_a[j] : *b;
            if (j < 0)
                node_delta(&in, &f);
            draw_node(&in, b, p, j < 0 && f.fade ? p : 256,
                      ms - f.delay, j < 0 ? f.stagger : 0);
        }
    }
    if (!ui.tk_on)
        scr_frame_end();
}

