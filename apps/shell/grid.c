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

/* Home's Music panel: a drift of random albums' covers, tiles flipping
   now and then to another album. The loader fills the pool (art.c); this
   side decides which albums the cells show, when they flip, and draws
   them. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/grid.h"
#include "shell/art.h"
#include "shell/layout.h"
#include "shell/widgets.h"
#include "fixedpoint.h"

/* ---------- home: the Music panel's artwork grid ----------
   Random albums' covers, bleeding off the panel's top, right and bottom,
   cut on its left edge; a colored tile stands in while a cover loads or
   when an album has none. Now and then one to three tiles flip like cards
   to another album: the starts of a series follow one another, never
   together, and a pause separates the series; the incoming face is asked
   of the loader during the pause, so no flip waits on the disk. */
#define HG_GAP      2
#define HG_XREL     (-48)       /* a sliver of the first column shows */
#define HG_YREL     (-14)
#define HG_PITCH    (HG_CELL + HG_GAP)
#define HG_SPEED    7           /* the drift, px/s */
#define HG_FLIP_MS  420
#define HG_LAG_MS   190         /* from one start to the next, plus jitter */
#define HG_PERSP    48          /* the near edge swells by this /256 */

static const unsigned hg_pal[] = {
    LCD_RGBPACK(0x4a, 0x7a, 0xb8), LCD_RGBPACK(0xe2, 0xcf, 0x3a),
    LCD_RGBPACK(0xc2, 0x56, 0x9c), LCD_RGBPACK(0x55, 0xb0, 0x77),
    LCD_RGBPACK(0xaa, 0xb3, 0x4c), LCD_RGBPACK(0xdf, 0x7d, 0xe4),
    LCD_RGBPACK(0x5c, 0xc4, 0xbd), LCD_RGBPACK(0xd3, 0x94, 0x2c),
    LCD_RGBPACK(0x7a, 0x72, 0xd9), LCD_RGBPACK(0xd0, 0x54, 0x60),
};
#define HG_NCOL ((int)ARRAYLEN(hg_pal))

static unsigned char hg_tilec[HG_N];    /* each tile's fallback color */
static bool hg_seeded, hg_vis;
static int hg_boot_used;    /* how many of the boot file's tiles the cells adopted */
static struct { signed char cell, to_slot; unsigned char to; unsigned long t0; } hg_fl[3];
static int hg_nfl;
static signed char hg_in[3];    /* the next series' incoming faces */
static int hg_nin;
static long hg_due;                     /* the tick the next series is due */
static long hg_born;                    /* the seed's tick: the save's clock */
static long hg_save_due;
static long hg_bag_retry;
static long hg_sx;                      /* the drift, 1/256 px */
static unsigned long hg_t;              /* the drift's last advance */

/* a pool slot asked to load the bag's next album, -1 when neither has
   room; the color tile stays up until the cover lands. The bag's first
   album not already on the board is served; a small library may leave
   only repeats, and then a repeat beats a bare color. */
static int hg_request(void)
{
    int s = -1;
    for (int t = 0; t < HGP_SLOTS; t++)
        if (hgp_state[t] == HGP_FREE)
        {
            s = t;
            break;
        }
    if (s < 0 || hg_bag_used >= hg_bag_n)
        return -1;
    int32_t *bag = hg_bag[hg_bag_a];
    int pick = hg_bag_used;
    for (int i = hg_bag_used; i < hg_bag_n; i++)
    {
        bool dup = false;
        for (int t = 0; t < HGP_SLOTS; t++)
            dup |= hgp_state[t] != HGP_FREE && hgp_state[t] != HGP_NONE
                   && hgp_seek[t] == bag[i];
        if (!dup)
        {
            pick = i;
            break;
        }
    }
    int32_t seek = bag[pick];
    bag[pick] = bag[hg_bag_used];
    hg_bag_used++;
    hgp_seek[s] = seek;
    hgp_state[s] = HGP_WANT;
    art_poke();
    return s;
}

static void hg_seed(void)
{
    if (hg_seeded)
        return;
    hg_seeded = true;
    struct tm *tm = get_time();
    srand(current_tick
              ^ (tm ? (tm->tm_hour * 60 + tm->tm_min) * 60 + tm->tm_sec : 0));
    for (int i = 0; i < HG_N; i++)
    {
        int c = rand() % HG_NCOL;
        /* not the tile to the left nor the one above */
        while ((i % HG_COLS && c == hg_tilec[i - 1])
               || (i >= HG_COLS && c == hg_tilec[i - HG_COLS]))
            c = rand() % HG_NCOL;
        hg_tilec[i] = c;
    }
    memset(hg_slot, -1, sizeof(hg_slot));
    /* the pool's states stay as they are: the loader may already have
       read the boot file's tiles into it while the UI was coming up */
    hg_bag_want = HGB_ASKED;
    art_poke();
    hg_bag_retry = current_tick + HZ / 2;
    hg_due = current_tick + 2 * HZ;
    hg_born = current_tick;
    hg_save_due = hg_born + 45 * HZ;
    hg_t = NOW_US();
}

/* run the series' clock; true while a flip wants frames on the screen.
   visible: home is up, Music selected, the light on — off it, flips end
   on their own time and no new series starts. */
bool hg_step(bool visible, bool *dirty)
{
    static unsigned seen;
    hg_vis = visible;
    hg_seed();      /* from the first pass: the grid fills while home
                       idles, not from the panel's first showing */
    unsigned long now = NOW_US();
    /* covers that landed since the last look */
    if (hgp_gen != seen)
    {
        seen = hgp_gen;
        if (visible)
            *dirty = true;
    }
    /* the bag resamples before it runs dry, so the walk works while the
       rest still serves — and briskly while it never filled, which is
       the database still coming up at boot */
    if (!hg_bag_want && hg_bag_n - hg_bag_used <= HG_BAG / 8
        && TIME_AFTER(current_tick, hg_bag_retry))
    {
        hg_bag_want = HGB_ASKED;
        hg_bag_retry = current_tick + (hg_bag_n ? 5 * HZ : HZ / 2);
        art_poke();
    }
    /* cells without a cover ask for one: last session's tiles first,
       till the database wakes, then the bag; an album without art is
       dropped and the bag's next tried in its place */
    for (int k = 0; k < HG_N; k++)
    {
        if (hg_slot[k] >= 0 && hgp_state[(int)hg_slot[k]] == HGP_NONE)
        {
            hgp_state[(int)hg_slot[k]] = HGP_FREE;
            hg_slot[k] = -1;
        }
        if (hg_slot[k] == -1)
            hg_slot[k] = hg_boot_used < hg_boot_n ? hg_boot_used++
                                                  : hg_request();
    }
    /* a loaded slot no cell, series, or flip holds goes back to the
       pool: whatever lets one slip (the stamp race above all), it must
       not shrink the pool for good. The boot file's tiles still waiting
       for adoption are the one legitimate unheld kind. */
    static long hg_sweep_due;
    if (TIME_AFTER(current_tick, hg_sweep_due))
    {
        hg_sweep_due = current_tick + HZ;
        bool held[HGP_SLOTS] = {false};
        for (int k = 0; k < HG_N; k++)
            if (hg_slot[k] >= 0)
                held[(int)hg_slot[k]] = true;
        for (int i = 0; i < hg_nin; i++)
            if (hg_in[i] >= 0)
                held[hg_in[i]] = true;
        for (int i = 0; i < hg_nfl; i++)
            if (hg_fl[i].to_slot >= 0)
                held[(int)hg_fl[i].to_slot] = true;
        for (int s = 0; s < HGP_SLOTS; s++)
            if (!held[s] && !(s >= hg_boot_used && s < hg_boot_n)
                && (hgp_state[s] == HGP_OK || hgp_state[s] == HGP_NONE))
            {
                hgp_state[s] = HGP_FREE;
                hg_swept++;
            }
    }
    /* every so often the grid as it stands becomes the next boot's
       file; a much sparser grid than the file already holds is not
       worth a regression, so those passes are let by. So is the grid
       the file holds already: off screen it stands still, and saving
       it every 90 s all the same woke the drive each time (396 saves
       in one session on device). */
    if (!hg_save_want && TIME_AFTER(current_tick, hg_save_due))
    {
        static uint32_t saved_sig;
        int n = 0;
        uint32_t sig = 0;
        for (int k = 0; k < HG_N; k++)
            if (hg_slot[k] >= 0 && hgp_state[(int)hg_slot[k]] == HGP_OK)
            {
                n++;
                sig = sig * 31 + (uint32_t)hgp_seek[(int)hg_slot[k]] + k + 1;
            }
        if (n >= 12 && n + 4 >= hg_saved_n && sig != saved_sig)
        {
            saved_sig = sig;
            hg_save_want = true;
            art_poke();
        }
        hg_save_due = current_tick + 90 * HZ;
    }
    /* the grid drifts left; past a full pitch the columns shift, the one
       off the left edge comes back on the right with fresh colors */
    unsigned long dt = now - hg_t;
    hg_t = now;
    if (visible)
    {
        long last = hg_sx;
        hg_sx += (long)MIN(dt, 200000ul) * HG_SPEED * 256 / 1000000;
        if (hg_sx >= HG_PITCH * 256L)
        {
            hg_sx -= HG_PITCH * 256L;
            for (int r = 0; r < HG_ROWS; r++)
            {
                if (hg_slot[r * HG_COLS] >= 0)
                    hgp_state[(int)hg_slot[r * HG_COLS]] = HGP_FREE;
                for (int c = 0; c < HG_COLS - 1; c++)
                {
                    hg_tilec[r * HG_COLS + c] = hg_tilec[r * HG_COLS + c + 1];
                    hg_slot[r * HG_COLS + c] = hg_slot[r * HG_COLS + c + 1];
                }
            }
            for (int r = 0; r < HG_ROWS; r++)
            {
                int i = r * HG_COLS + HG_COLS - 1;
                int c = rand() % HG_NCOL;
                while (c == hg_tilec[i - 1] || (r && c == hg_tilec[i - HG_COLS]))
                    c = rand() % HG_NCOL;
                hg_tilec[i] = c;
                hg_slot[i] = -1;        /* a fresh album, asked for above */
            }
            /* a flip caught on the leaving column goes with it */
            for (int i = 0; i < hg_nfl; )
                if (hg_fl[i].cell % HG_COLS == 0)
                {
                    if (hg_fl[i].to_slot >= 0)
                        hgp_state[(int)hg_fl[i].to_slot] = HGP_FREE;
                    hg_fl[i] = hg_fl[--hg_nfl];
                }
                else
                    hg_fl[i++].cell--;
            if (!hg_nfl)
                hg_due = current_tick + (2 + rand() % 4) * HZ;
        }
        if (hg_sx != last)
            *dirty = true;
    }
    for (int i = 0; i < hg_nfl; )
    {
        if ((long)(now - hg_fl[i].t0) >= HG_FLIP_MS * 1000L)
        {
            int c = hg_fl[i].cell;
            hg_tilec[c] = hg_fl[i].to;
            if (hg_slot[c] >= 0)
                hgp_state[(int)hg_slot[c]] = HGP_FREE;
            hg_slot[c] = hg_fl[i].to_slot >= 0 ? hg_fl[i].to_slot : -1;
            hg_fl[i] = hg_fl[--hg_nfl];
            if (!hg_nfl)        /* the series is over: a pause */
                hg_due = current_tick + (2 + rand() % 4) * HZ;
        }
        else
            i++;
    }
    if (!visible)
        return false;
    if (!hg_nfl && TIME_AFTER(current_tick, hg_due))
    {
        if (!hg_nin)
        {
            /* the pause begins the next series' loads; the flips start
               once every incoming face is a cover in hand */
            int n = 1 + rand() % 3;
            for (int i = 0; i < n; i++)
                hg_in[hg_nin++] = hg_request();
            hg_due = current_tick + HZ / 4;
            return hg_nfl > 0;
        }
        for (int i = 0; i < hg_nin; i++)
        {
            int in = hg_in[i];
            if (in >= 0 && hgp_state[in] == HGP_NONE)
            {
                /* no art: let it go, try the bag's next */
                hgp_state[in] = HGP_FREE;
                hg_in[i] = in = hg_request();
            }
            else if (in < 0)
                hg_in[i] = in = hg_request();
            if (in >= 0 && hgp_state[in] == HGP_WANT)
            {
                hg_due = current_tick + HZ / 4;
                return hg_nfl > 0;
            }
        }
        unsigned long t0 = now;
        int n = 0;
        for (int i = 0; i < hg_nin; i++)
        {
            int in = hg_in[i];
            if (in < 0 || hgp_state[in] != HGP_OK)
                continue;       /* the bag ran dry: a smaller series */
            int cell = -1;
            for (int tries = 0; tries < 2 * HG_N && cell < 0; tries++)
            {
                int c = rand() % HG_N;
                bool dup = false;
                for (int j = 0; j < n; j++)
                    dup |= hg_fl[j].cell == c;
                if (!dup)
                    cell = c;
            }
            if (cell < 0)
            {
                hgp_state[in] = HGP_FREE;
                continue;
            }
            hg_fl[n].cell = cell;
            hg_fl[n].to_slot = in;
            hg_fl[n].to = (hg_tilec[cell] + 1 + rand() % (HG_NCOL - 1))
                          % HG_NCOL;
            hg_fl[n].t0 = t0;
            t0 += (HG_LAG_MS + rand() % 120) * 1000ul;
            n++;
        }
        hg_nfl = n;
        hg_nin = 0;
        if (!n)
            hg_due = current_tick + (2 + rand() % 4) * HZ;
    }
    return hg_nfl > 0;
}

/* a flip on view wants the next frame too: the loop's second look at anim,
   past update(), would drop it and show only the flip's two ends */
/* the panel is on screen: its drift needs frames */
bool hg_showing(void) { return hg_vis; }

bool hg_moving(void)
{
    return hg_nfl > 0 && hg_vis;
}

/* one tile at fx8, 1/256 px; p 0..256 turns it: the width follows the
   cosine, front to the half, back after, and the edge coming near swells.
   xclip cuts what crosses the panel's left edge. A still tile blends its
   vertical edges by the subpixel part: the drift moves less than a pixel
   between frames, and whole-pixel steps would tick. */
static void hg_tile(long fx8, int y, unsigned col, int p, int a, int xclip)
{
    int x = (int)(fx8 >> 8), frac = (int)(fx8 & 255);
    if (p <= 0 || p >= 256)
    {
        int xl = frac ? x + 1 : x;      /* the first pixel fully covered */
        int w = HG_CELL - (frac != 0);
        if (frac && x >= xclip)
            fill_a(x, y, 1, HG_CELL, col, a * (256 - frac) / 256);
        w -= MAX(xclip - xl, 0);
        fill_a(MAX(xl, xclip), y, w, HG_CELL, col, a);
        if (frac && x + HG_CELL >= xclip)
            fill_a(x + HG_CELL, y, 1, HG_CELL, col, a * frac / 256);
        return;
    }
    x += frac >= 128;   /* the flip's own motion hides the pixel step */
    int deg = p * 180 / 256;
    long f = fp14_cos(deg), s = fp14_sin(deg);
    int wv = (int)(HG_CELL * (f < 0 ? -f : f) >> 14);
    if (wv < 2)
        return;
    int swell = (int)((HG_CELL * HG_PERSP >> 8) * s >> 14);
    int hl = HG_CELL + (f >= 0 ? swell : -swell);
    int hr = 2 * HG_CELL - hl;
    int cx = x + HG_CELL / 2, cy = y + HG_CELL / 2;
    for (int i = 0; i < wv; i++)
    {
        int px = cx - wv / 2 + i;
        if (px < xclip)
            continue;
        int hh = hl + (hr - hl) * i / (wv > 1 ? wv - 1 : 1);
        fill_a(px, cy - hh / 2, 1, hh, col, a);
    }
}

/* a cover tile at rest: at its own size and on whole rows, the drift's
   subpixel part is one weight for the whole tile. Each pixel is the mix
   of two neighbours in its row, and the two edge columns weigh by how
   much of them the tile covers, as fill_a does for the color tiles.
   Pixel for pixel what art.c's scale_cover draws there, without its sampling:
   the grid is 35,000 of them a frame, 25 ms of a 33 ms frame on device. */
static void hg_tile_cover(const fb_data *src, long fx8, int y, int a, int xclip)
{
    int x = (int)(fx8 >> 8), f = (int)(fx8 & 255);
    int xl = MAX(x, xclip), xr = MIN(x + HG_CELL + (f != 0), LCD_WIDTH);
    int yt = MAX(y, 0), yb = MIN(y + HG_CELL, LCD_HEIGHT);
    unsigned a32 = a * 32 / 256;
    if (xl >= xr || yt >= yb || !a32)
        return;
    uint32_t w = (256 - f) >> 3;        /* the right neighbour's share, /32 */
    /* the tile's columns between its two edge ones, 1..HG_CELL - 1 */
    int j0 = MAX(xl - x, 1), j1 = MIN(xr - x, HG_CELL);
    /* the edge columns: the first pixel of the row, the last one */
    unsigned al = xl == x ? a * (256 - f) / 256 * 32 / 256 : 0;
    unsigned ar = xr > x + HG_CELL ? a * f / 256 * 32 / 256 : 0;
    for (int r = yt; r < yb; r++)
    {
        const fb_data *s = src + (r - y) * HG_CELL;
        fb_data *d = fb + r * fb_stride;
        if (al)
            put_px(d + x, spread(s[0]), al);
        if (ar)
            put_px(d + x + HG_CELL, spread(s[HG_CELL - 1]), ar);
        if (j0 >= j1)
            continue;
        uint32_t p = spread(s[j0 - 1]);
        for (int j = j0; j < j1; j++)
        {
            uint32_t q = spread(s[j]);
            put_px(d + x + j, ((p * (32 - w) + q * w) >> 5) & M_GRB, a32);
            p = q;
        }
    }
}

/* a cover face mid-flip: the trapezoid's columns sample the tile nearest.
   Down a column the source row of screen row r is r * HG_CELL / hh:
   stepped with its remainder carried, the same rows without a division
   a pixel — three faces turning are 9,000 of them a frame. */
static void hg_flip_cover(const fb_data *src, long fx8, int y, int p, int a, int xclip)
{
    int x = (int)(fx8 >> 8) + ((fx8 & 255) >= 128);
    int deg = p * 180 / 256;
    long f = fp14_cos(deg), s = fp14_sin(deg);
    int wv = (int)(HG_CELL * (f < 0 ? -f : f) >> 14);
    if (wv < 2)
        return;
    int swell = (int)((HG_CELL * HG_PERSP >> 8) * s >> 14);
    int hl = HG_CELL + (f >= 0 ? swell : -swell);
    int hr = 2 * HG_CELL - hl;
    int cx = x + HG_CELL / 2, cy = y + HG_CELL / 2;
    unsigned a32 = a * 32 / 256;
    if (!a32)
        return;
    for (int i = 0; i < wv; i++)
    {
        int px = cx - wv / 2 + i;
        if (px < xclip || px < 0 || px >= LCD_WIDTH)
            continue;
        int hh = hl + (hr - hl) * i / (wv - 1);
        int top = cy - hh / 2;
        int r0 = MAX(-top, 0), r1 = MIN(hh, LCD_HEIGHT - top);
        if (r0 >= r1)
            continue;
        int q = HG_CELL / hh, rem = HG_CELL % hh;
        int acc = r0 * HG_CELL % hh;
        const fb_data *s = src + i * HG_CELL / wv + r0 * HG_CELL / hh * HG_CELL;
        fb_data *d = fb + (top + r0) * fb_stride + px;
        for (int r = r0; r < r1; r++, d += fb_stride)
        {
            put_px(d, spread(*s), a32);
            s += q * HG_CELL;
            acc += rem;
            if (acc >= hh)
            {
                acc -= hh;
                s += HG_CELL;
            }
        }
    }
}

void draw_hgrid(int x0, int dy, int a)
{
    unsigned long now = NOW_US();
    for (int k = 0; k < HG_N; k++)
    {
        long fx8 = 256L * (x0 + HG_XREL + (k % HG_COLS) * HG_PITCH) - hg_sx;
        int y = HG_YREL + (k / HG_COLS) * HG_PITCH + dy;
        if ((int)(fx8 >> 8) + HG_CELL <= x0)
            continue;
        int p = 0;
        unsigned col = hg_pal[hg_tilec[k]];
        const fb_data *img = hg_slot[k] >= 0 && hgp_state[(int)hg_slot[k]] == HGP_OK
                             ? hgp_px + hg_slot[k] * HGP_PX : NULL;
        for (int i = 0; i < hg_nfl; i++)
            if (hg_fl[i].cell == k)
            {
                long us = (long)(now - hg_fl[i].t0);
                p = clampi(us / (HG_FLIP_MS * 1000L / 256), 0, 256);
                if (p >= 128)    /* the incoming face */
                {
                    col = hg_pal[hg_fl[i].to];
                    int in = hg_fl[i].to_slot;
                    img = in >= 0 && hgp_state[in] == HGP_OK
                          ? hgp_px + in * HGP_PX : NULL;
                }
                break;
            }
        if (img && (p <= 0 || p >= 256))
            hg_tile_cover(img, fx8, y, a, x0);
        else if (img)
            hg_flip_cover(img, fx8, y, p, a, x0);
        else
            hg_tile(fx8, y, col, p, a, x0);
    }
}
