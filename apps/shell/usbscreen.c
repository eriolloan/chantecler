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

/* The screens the interface draws with the browser out of the way: the
   USB screen (for the core's usb_screen.c), the restart prompt after an
   update, Rebuild Library's wait, and the charging screen. Each one owns
   the screen while it runs, draws straight into the framebuffer and
   drives its own button loop. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/usbscreen.h"
#include "shell/widgets.h"
#include "shell/stats.h"
#include "bitmaps/usb_dock.h"
#include "shell/toast_art.h"    /* the battery's marks */
#include "powermgmt.h"
#include "rolo.h"

/* ---------- the USB screen, drawn for the core's (usb_screen.c) ---------- */
/* Two states, each three parts that rise into place while fading in, one
   after the other: connected (title, subtitle, the dock connector), and
   the host done with the disk (a tick drawn into its ring, title,
   subtitle). One state goes to the other by playing its way in
   backwards. */
#define USB_RISE    40      /* px each part rises as it fades in */
#define T_USB_RISE  420     /* ms, each part */
#define T_USB_STATE (200 + T_USB_RISE)  /* ms, a state's way in */
#define USB_ART_X   78
#define T_TICK_RING 420     /* ms, the ring draws itself, from the part's start */
#define T_TICK_IN   300     /* ms, then the stroke, from the part's start */
#define T_TICK_DRAW 260
enum { USB_IN, USB_STOPPED, USB_NONE };
enum { UP_TITLE, UP_SUB, UP_DOCK, UP_TICK };
static const struct usbpart { char what; short y, delay; const char *s; }
usb_parts[2][3] = {
    {   /* the title at the mock-up's baseline */
        { UP_TITLE, 40, 0, "USB connected" },
        { UP_SUB, 73, 70, "Eject before disconnecting" },
        { UP_DOCK, 110, 200, NULL },
    },
    {
        { UP_TICK, 0, 0, NULL },
        { UP_TITLE, 140, 130, "Disconnected" },
        { UP_SUB, 173, 200, "You can unplug safely" },
    },
};
static bool usb_up;
static bool upd_dirty;      /* the restart prompt was answered Later */
static int usb_min, usb_lvl, usb_font = -1, usb_state = USB_NONE;

static void usb_bar(void)
{
    struct tm *tm = rb->get_time();
    usb_min = tm ? tm->tm_min : -1;
    usb_lvl = rb->battery_level();
    draw_statusbar(LCD_WIDTH);
}

/* the dock connector is a coverage mask (white: none, black: full),
   painted in the accent: it follows the theme with nothing made for it.
   vis 0..256 fades it in. */
static void usb_art(int y, int vis)
{
    /* mixed per channel at 8 bits, not blend_at's 5: its rounding turns
       the light tints grey */
    const fb_data *m = (const fb_data *)usb_dock;
    for (int j = 0; j < BMPHEIGHT_usb_dock; j++, m += BMPWIDTH_usb_dock)
    {
        if (y + j >= LCD_HEIGHT)
            break;
        fb_data *d = fb + (y + j) * fb_stride + USB_ART_X;
        for (int i = 0; i < BMPWIDTH_usb_dock; i++)
        {
            int g = 63 - ((m[i] >> 5) & 63);    /* green: the finest channel */
            if (g)
                d[i] = mix(d[i], C_LINE, (g * 256 / 63) * vis >> 8);
        }
    }
}

/* The tick, the mock-up's: a ring 3 px wide, and a stroke 4 px wide over
   it, out of it at the top right. Its pixels are computed once, in 1/64
   px, each with its coverage and how far along its line it lies (the
   ring's angle clockwise from 12 o'clock, the stroke's length), for it to
   draw itself. */
#define TICK_CX Q6(159.5)
#define TICK_CY Q6(88.5)
struct tickpx { short x, y, u; unsigned char cov, ring; };
static struct tickpx tickpx[1600];
static int ntick, tick_len;

static void tick_init(void)
{
    static const int px[3] = { Q6(150.10), Q6(160.83), Q6(193.11) };
    static const int py[3] = { Q6(85.69), Q6(99.51), Q6(66.42) };
    int len[2];
    for (int k = 0; k < 2; k++)
    {
        int dx = px[k + 1] - px[k], dy = py[k + 1] - py[k];
        len[k] = isqrt(dx * dx + dy * dy);
    }
    tick_len = len[0] + len[1];
    for (int y = 54; y < 124; y++)
        for (int x = 125; x < 198; x++)
        {
            int cx = x * 64 + 32, cy = y * 64 + 32;
            int dx = cx - TICK_CX, dy = cy - TICK_CY;
            int d = isqrt(dx * dx + dy * dy);
            int c = MIN(cov64(Q6(31.5) - d), cov64(d - Q6(28.5)));
            if (c && ntick < (int)ARRAYLEN(tickpx))
                tickpx[ntick++] = (struct tickpx){ x, y, angle_cw(dx, dy),
                                                 c * 255 / 64, 1 };
            /* the stroke's two segments, square ends, the corner round */
            int best = 0, bu = 0;
            for (int k = 0; k < 2; k++)
            {
                int vx = px[k + 1] - px[k], vy = py[k + 1] - py[k];
                int wx = cx - px[k], wy = cy - py[k];
                int s = (wx * vx + wy * vy) / len[k];       /* along */
                int n = (wx * vy - wy * vx) / len[k];       /* across */
                int cc = cov64(Q6(2) - (n < 0 ? -n : n))
                         * MIN(cov64(s), cov64(len[k] - s)) / 64;
                if (cc > best)
                {
                    best = cc;
                    bu = (k ? len[0] : 0) + clampi(s, 0, len[k]);
                }
            }
            int jx = cx - px[1], jy = cy - py[1];
            int cj = cov64(Q6(2) - isqrt(jx * jx + jy * jy));
            if (cj > best)
            {
                best = cj;
                bu = len[0];
            }
            if (best && ntick < (int)ARRAYLEN(tickpx))
                tickpx[ntick++] = (struct tickpx){ x, y, bu, best * 255 / 64, 0 };
        }
}

/* the tick dy px low, vis 0..256 faded in, its ring and stroke drawn
   0..256 of their way */
static void usb_tick(int dy, int vis, int ring, int stroke)
{
    int rl = ring * (1024 + 8) / 256, sl = stroke * (tick_len + 64) / 256;
    for (int i = 0; i < ntick; i++)
    {
        const struct tickpx *p = &tickpx[i];
        int y = p->y + dy;
        if (y >= LCD_HEIGHT)
            continue;
        /* the drawn end softened over 1 px; the mock-up's opacities, the
           ring 50 %, the stroke 75 % */
        int f = p->ring ? clampi((rl - p->u) * 32, 0, 256)
                        : clampi((sl - p->u) * 4, 0, 256);
        if (!f)
            continue;
        int a = ((p->cov * (p->ring ? 128 : 192) >> 8) * f >> 8) * vis >> 8;
        fb_data *d = fb + y * fb_stride + p->x;
        *d = mix(*d, C_LINE, a);
    }
}

/* a state t ms into its way in */
static void usb_frame(int state, long t)
{
    fill(0, SB_H, LCD_WIDTH, LCD_HEIGHT - SB_H, C_BG);
    for (int i = 0; i < 3; i++)
    {
        const struct usbpart *pt = &usb_parts[state][i];
        long e = t - pt->delay;
        if (e <= 0)
            continue;
        int p = ease(MIN(256, (int)(e * 256 / T_USB_RISE)));
        int dy = USB_RISE * (256 - p) / 256;
        switch (pt->what)
        {
            case UP_TITLE:
            {
                /* the title's size is this screen's only */
                int tf = usb_font >= 0 ? usb_font : fonts[F_TITLE], w;
                rb->font_getstringsize((const unsigned char *)pt->s, &w, NULL, tf);
                rb->lcd_setfont(tf);
                rb->lcd_set_foreground(mix(C_BG, C_FG, p));
                rb->lcd_putsxy((LCD_WIDTH - w) / 2, pt->y + dy,
                               (const unsigned char *)pt->s);
                break;
            }
            case UP_SUB:
                text((LCD_WIDTH - text_w(pt->s, F_SUB)) / 2, pt->y + dy, pt->s,
                     F_SUB, mix(C_BG, C_MUTED, p));
                break;
            case UP_DOCK:
                usb_art(pt->y + dy, p);
                break;
            case UP_TICK:
                usb_tick(dy, p, ease(MIN(256, (int)(e * 256 / T_TICK_RING))),
                         e <= T_TICK_IN ? 0 :
                         ease(MIN(256, (int)((e - T_TICK_IN) * 256 / T_TICK_DRAW))));
                break;
        }
    }
}

/* from the state shown to another: the first's way in backwards, then
   the other's */
static void usb_play(int to)
{
    long back = usb_state == USB_NONE ? 0 : T_USB_STATE, t;
    boost(&usb_up, true);
    unsigned long t0 = NOW_US();
    do
    {
        t = (NOW_US() - t0) / 1000;
        if (t < back)
            usb_frame(usb_state, back - t);
        else
            usb_frame(to, MIN(t - back, T_USB_STATE));
        rb->lcd_update_rect(0, SB_H, LCD_WIDTH, LCD_HEIGHT - SB_H);
        rb->yield();
    } while (t < back + T_USB_STATE);
    boost(&usb_up, false);
    usb_state = to;
}

bool shell_usb_begin(void)
{
    if (!shell_up)
        return false;
    rb->viewportmanager_theme_enable(SCREEN_MAIN, false, NULL);
    rb->lcd_set_viewport(&vp_full);
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    usb_bar();
    usb_font = rb->font_load(big_font_files[font_theme]);
    if (!ntick)
        tick_init();
    /* every glyph drawn once, cached while the font files are still
       there: once the disk is the host's, only the cache is left */
    usb_frame(USB_IN, T_USB_STATE);
    usb_frame(USB_STOPPED, T_USB_STATE);
    text_w("0123456789:%", F_CAP);
    fill(0, SB_H, LCD_WIDTH, LCD_HEIGHT - SB_H, C_BG);
    rb->lcd_update();
    rb->backlight_on();
    return true;
}

void shell_usb_show(void)
{
    usb_play(USB_IN);
}

void shell_usb_stopped(bool stopped)
{
    int to = stopped ? USB_STOPPED : USB_IN;
    if (to == usb_state)
        return;
    rb->backlight_on();
    usb_play(to);
}

void shell_usb_end(void)
{
    if (usb_font >= 0)
        rb->font_unload(usb_font);
    usb_font = -1;
    usb_state = USB_NONE;
}

void shell_usb_tick(void)
{
    struct tm *tm = rb->get_time();
    if ((tm ? tm->tm_min : -1) == usb_min && rb->battery_level() == usb_lvl)
        return;
    usb_bar();
    rb->lcd_update_rect(0, 0, LCD_WIDTH, SB_H);
}

/* the big title the USB and battery screens share, centred */
void big_title(int f, const char *s, int y, unsigned c)
{
    int tf = f >= 0 ? f : fonts[F_TITLE], w;
    rb->font_getstringsize((const unsigned char *)s, &w, NULL, tf);
    rb->lcd_setfont(tf);
    rb->lcd_set_foreground(c);
    rb->lcd_putsxy((LCD_WIDTH - w) / 2, y, (const unsigned char *)s);
}

/* ---------- restart after an update ---------- */
/* A new firmware copied over USB: restart now or later, on the selector of
   Time & Date, Restart chosen. The wheel or LEFT/RIGHT choose, SELECT
   answers, MENU is Later. Restarting, the screen says so and fills a bar
   as ROLO loads, flushes and jumps. */
#define UPD_SEG_Y   150
#define UPD_BAR_X   100
#define UPD_BAR_Y   170
#define UPD_BAR_W   120

/* the title, the subtitle under it whatever the theme's title font; the
   pair ends at bottom */
static void upd_screen(const char *title, const char *sub, int bottom)
{
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    usb_bar();
    int sy = bottom - font_h[F_SUB];
    big_title(-1, title, sy - font_h[F_TITLE], C_FG);
    text((LCD_WIDTH - text_w(sub, F_SUB)) / 2, sy, sub, F_SUB, C_MUTED);
}

static void upd_draw(struct tween *seg, int sel, unsigned long now)
{
    upd_screen("Update installed", "Restart your iPod to use it", UPD_SEG_Y - 18);
    static const char *const lab[2] = { "Restart", "Later" };
    w_seg(HOME_X, UPD_SEG_Y, LCD_WIDTH - 2 * HOME_X, lab, 2, tw_at(seg, now), sel,
          256, 256);
    rb->lcd_update();
}

/* ROLO's steps: 0 loading, 1 loaded, 2 flushed, 3 jumping */
static void UNUSED_ATTR upd_progress(int step)
{
    if (step == 0)
        upd_screen("Restarting", "Back in a few seconds", UPD_BAR_Y - 18);
    w_bar(UPD_BAR_X, UPD_BAR_Y, UPD_BAR_W, 4, met->radius ? 2 : 0, step + 1, 4,
          C_SURFACE, C_ACCENT);
    rb->lcd_update();
}

/* General's Rebuild Library: playback stops, for the commit's memory and
   because nothing it plays from will be left, and the core removes the
   database and builds it anew. The screen is held meanwhile: there is no
   library to show. Its stages: the play counts saved and the old files
   removed, the walk (the first half of the bar, when the files can be
   counted ahead), the commit (the second), the play counts put back.
   Plugged in on the way, the walk gives up and the core starts over
   once out. */
void lib_rebuild(void)
{
    enum { PREPARING, WALKING, SAVING, FINISHING };
    struct tagcache_stat *st = rb->tagcache_get_stat();
    int n0 = st->rebuilds, stage = PREPARING;
    rb->audio_stop();
    tagcache_rebuild();
    rb->button_clear_queue();
    while ((st = rb->tagcache_get_stat())->rebuilds == n0)
    {
        /* the walk is the core at work with no database left: a scan
           this waits behind still has one */
        if (st->commit_step > 0)
            stage = SAVING;
        else if (stage == SAVING)
            stage = FINISHING;
        else if (stage == PREPARING && !st->ready && st->phase != TC_PH_IDLE
                 && st->phase != TC_PH_READERS)
            stage = WALKING;
        char sub[32];
        int bar = stage == FINISHING ? 256 : 0;
        rb->strlcpy(sub, stage == PREPARING ? "Preparing" : stage == SAVING ? "Saving"
                         : "Finishing", sizeof(sub));
        if (stage == WALKING)
        {
            rb->snprintf(sub, sizeof(sub), "%d files", st->processed_entries);
            bar = st->progress >= 0 ? st->progress * 128 / 100 : BAR_UNKNOWN;
        }
        else if (stage == SAVING)
            bar = 128 + (st->commit_step - 1) * 128
                        / MAX(1, tagcache_get_max_commit_step());
        upd_screen("Rebuilding Library", sub, UPD_BAR_Y - 18);
        w_bar(UPD_BAR_X, UPD_BAR_Y, UPD_BAR_W, 4, met->radius ? 2 : 0,
              bar, 256, C_SURFACE, C_ACCENT);
        rb->lcd_update();
        rb->reset_poweroff_timer();
        long b = rb->button_get_w_tmo(HZ / 10);
        if (b & SYS_EVENT)
            rb->default_event_handler(b);
    }
    if (st->ready)
    {
        char n[24];
        rb->snprintf(n, sizeof(n), "%d tracks", st->total_entries);
        toast_show(TK_DONE, TI_KIND, "Library rebuilt", n);
    }
}

/* -1: the interface is not up, the core asks; 0: later; 1: restart, the
   restarting screen up and ROLO set to fill its bar */
int shell_ask_restart(void)
{
    if (!shell_up)
        return -1;
    struct tween seg;
    int sel = 0;
    tw_set(&seg, 0);
    rb->backlight_on();
    rb->button_clear_queue();
    for (;;)
    {
        unsigned long now = NOW_US();
        upd_draw(&seg, sel, now);
        long b = rb->button_get_w_tmo(tw_moving(&seg, now) ? 1 : HZ);
        if (b == BUTTON_NONE)
            continue;
        if (b & SYS_EVENT)
        {
            /* plugged in again: asked again once it is out */
            if (rb->default_event_handler(b) == SYS_USB_CONNECTED)
            {
                sel = 1;
                break;
            }
            continue;
        }
        int to = sel;
        switch (b)
        {
            case BUTTON_SCROLL_FWD: case BUTTON_SCROLL_FWD | BUTTON_REPEAT:
            case BUTTON_RIGHT:
                to = 1;
                break;
            case BUTTON_SCROLL_BACK: case BUTTON_SCROLL_BACK | BUTTON_REPEAT:
            case BUTTON_LEFT:
                to = 0;
                break;
        }
        if (to != sel)
        {
            tick();
            sel = to;
            /* now, not the frame's: the wait may have lasted seconds */
            tw_go(&seg, sel * 256, NOW_US(), T_CLK_STEP);
        }
        if (b == (BUTTON_SELECT | BUTTON_REL))
            break;
        if (b == (BUTTON_MENU | BUTTON_REL))
        {
            sel = 1;
            break;
        }
    }
    if (sel == 0)
    {
#ifdef HAVE_ROLO
        rolo_progress = upd_progress;
#endif
        return 1;
    }
    upd_dirty = true;
    return 0;
}

/* ---------- the charging screen: the iPod turned off as it charges ---------- */
/* Turned off with power in, the iPod stays up on this screen instead,
   playback paused, the backlight going off as it does unplugged. Power
   out, it turns off; a button pressed while lit goes home; turned off
   again, it is. The way in is the USB screen's: the battery, the title,
   the subtitle rising into place one after the other, the level filling
   up behind, then its mark: the bolt fading in, or once full, the tick
   drawing itself. Charging becoming charged fills the rest up, the bolt
   and the texts fading out, the new ones rising in. */
#define LVL_X0      Q6(4.5) /* the level's span in it, 1/64 px */
#define LVL_X1      Q6(78.5)
#define LVL_Y0      8
#define LVL_Y1      44
#define LVL_R       Q6(2)   /* its right corners, part full */
#define T_LVL_IN    250     /* ms, the level starts filling, from the way in */
#define T_FILL      700     /* ms, empty to full */
#define T_BOLT      200
#define T_SWAP_OUT  150     /* ms, the texts and the bolt going */
enum { CH_CHARGING, CH_CHARGED };
struct charge {
    int st, lvl, from;      /* the state; its level, the one it fills from, 0..256 */
    bool again;             /* charging become charged: the battery already up */
    char pct[8], was[8];    /* charging's subtitle, now and as it goes */
};
static const char *const charge_title[] = { "Charging", "Charged" };
static int charge_font = -1;

/* full: the charger done, or the gauge at the top */
static bool charge_full(int pct)
{
    return pct >= 100 || (pct >= 90 && !rb->charging_state());
}

/* the level f 0..256 of the battery at x, y, vis 0..256: the full one cut
   at its right edge, its corners rounded */
static void batt_level(int x, int y, int f, int vis)
{
    if (f <= 0 || vis <= 0)
        return;
    if (f >= 256)
    {
        paint_mask(x, y, ART_BATT_FULL_W, ART_BATT_FULL_H, art_batt_full, C_ACCENT, vis);
        return;
    }
    int r = LVL_X0 + (LVL_X1 - LVL_X0) * f / 256;
    int iw = MIN((r >> 6) + 1, ART_BATT_FULL_W);
    for (int j = LVL_Y0; j < LVL_Y1; j++)
    {
        const unsigned char *m = art_batt_full + j * ART_BATT_FULL_W;
        fb_data *d = fb + (y + j) * fb_stride + x;
        int cy = j * 64 + 32;
        int ey = MAX(Q6(LVL_Y0) + LVL_R - cy, cy - (Q6(LVL_Y1) - LVL_R));
        for (int i = 0; i < iw; i++)
        {
            if (!m[i])
                continue;
            int ex = i * 64 + 32 - (r - LVL_R);
            int c = ex > 0 && ey > 0 ? cov64(LVL_R - isqrt(ex * ex + ey * ey))
                                     : cov64(r - (i * 64 + 32));
            if (c)
                d[i] = mix(d[i], C_ACCENT,
                           ((m[i] + (m[i] >> 7)) * c >> 6) * vis >> 8);
        }
    }
}

/* the tick on the full level, drawn 0..256 of its way */
static void batt_tick(int x, int y, int drawn)
{
    int sl = drawn * (255 + 8) / 256;
    x += ART_BATT_TICK_X;
    y += ART_BATT_TICK_Y;
    for (int j = 0; j < ART_BATT_TICK_H; j++)
    {
        const unsigned char *m = art_batt_tick + j * ART_BATT_TICK_W;
        const unsigned char *u = art_batt_tick_pos + j * ART_BATT_TICK_W;
        fb_data *d = fb + (y + j) * fb_stride + x;
        for (int i = 0; i < ART_BATT_TICK_W; i++)
        {
            /* the drawn end softened over about a pixel */
            int f = m[i] ? clampi((sl - u[i]) * 32, 0, 256) : 0;
            if (f)
                d[i] = mix(d[i], C_ONSEL, (m[i] + (m[i] >> 7)) * f >> 8);
        }
    }
}

/* how long its way in lasts, ms */
static long charge_len(const struct charge *c)
{
    long fill = T_FILL * (c->lvl - c->from) / 256;
    long mark = (c->again ? T_SWAP_OUT : T_LVL_IN) + fill
                + (c->st == CH_CHARGED ? T_TICK_DRAW : T_BOLT);
    return MAX(mark, c->again ? T_SWAP_OUT + 70 + T_USB_RISE : 130 + T_USB_RISE);
}

/* a part rising into place, e ms after it starts: how far, 0..256 */
static int rise(long e)
{
    return e <= 0 ? 0 : ease(MIN(256, (int)(e * 256 / T_USB_RISE)));
}

/* its way in, t ms along */
static void charge_frame(const struct charge *c, long t)
{
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    int pb = c->again ? 256 : rise(t);
    int by = BATT_Y + USB_RISE * (256 - pb) / 256;
    paint_mask(BATT_X, by, ART_BATT_BODY_W, ART_BATT_BODY_H, art_batt_body, C_LINE, pb);
    /* charging become charged: the bolt gone before the rest fills */
    long l0 = c->again ? T_SWAP_OUT : T_LVL_IN, fill_ms = T_FILL * (c->lvl - c->from) / 256;
    int f = c->lvl;
    if (t < l0 + fill_ms)
        f = c->from + (c->lvl - c->from)
                      * ease(clampi((int)((t - l0) * 256 / MAX(fill_ms, 1)), 0, 256)) / 256;
    batt_level(BATT_X, by, f, pb);
    long e = t - l0 - fill_ms;     /* into the mark */
    if (c->st == CH_CHARGED)
    {
        if (e > 0)
            batt_tick(BATT_X, by, ease(MIN(256, (int)(e * 256 / T_TICK_DRAW))));
    }
    else if (e > 0)
    {
        int v = MIN(256, (int)(e * 256 / T_BOLT)) * pb >> 8;
        int bx = BATT_X + ART_BATT_BOLT_X, bby = by + ART_BATT_BOLT_Y;
        paint_mask(bx, bby, ART_BATT_BOLT_EDGE_W, ART_BATT_BOLT_EDGE_H,
                   art_batt_bolt_edge, C_ACCENT, v);
        paint_mask(bx, bby, ART_BATT_BOLT_W, ART_BATT_BOLT_H, art_batt_bolt, C_ONSEL, v);
    }
    long t0 = 70;               /* the title's start, the subtitle 60 ms on */
    if (c->again)
    {
        /* charging's texts and bolt going */
        int v = 256 - MIN(256, (int)(t * 256 / T_SWAP_OUT));
        if (v > 0)
        {
            big_title(charge_font, charge_title[CH_CHARGING], 140, mix(C_BG, C_FG, v));
            text((LCD_WIDTH - text_w(c->was, F_SUB)) / 2, 173, c->was, F_SUB,
                 mix(C_BG, C_MUTED, v));
            int bx = BATT_X + ART_BATT_BOLT_X, bby = by + ART_BATT_BOLT_Y;
            paint_mask(bx, bby, ART_BATT_BOLT_EDGE_W, ART_BATT_BOLT_EDGE_H,
                       art_batt_bolt_edge, C_ACCENT, v);
            paint_mask(bx, bby, ART_BATT_BOLT_W, ART_BATT_BOLT_H, art_batt_bolt, C_ONSEL, v);
        }
        t0 = T_SWAP_OUT;
    }
    int p = rise(t - t0);
    if (p)
        big_title(charge_font, charge_title[c->st], 140 + USB_RISE * (256 - p) / 256,
                  mix(C_BG, C_FG, p));
    const char *sub = c->st == CH_CHARGED ? "You can unplug your iPod" : c->pct;
    p = rise(t - t0 - 60);
    if (p)
        text((LCD_WIDTH - text_w(sub, F_SUB)) / 2, 173 + USB_RISE * (256 - p) / 256,
             sub, F_SUB, mix(C_BG, C_MUTED, p));
}

/* the level now; false if it did not change */
static bool charge_read(struct charge *c)
{
    int pct = clampi(rb->battery_level(), 0, 100);
    char s[8];
    rb->snprintf(s, sizeof(s), "%d%%", pct);
    int lvl = charge_full(pct) ? 256 : pct * 256 / 100;
    if (lvl == c->lvl && !rb->strcmp(s, c->pct))
        return false;
    rb->strlcpy(c->pct, s, sizeof(c->pct));
    c->lvl = lvl;
    return true;
}

/* until a button goes home; or it turns off */
void charge_screen(void)
{
    if (rb->audio_status() & AUDIO_STATUS_PLAY)
        rb->audio_pause();
    /* dark as soon as unplugged it would be */
    rb->backlight_set_timeout_plugged(rb->global_settings->backlight_timeout);
    rb->viewportmanager_theme_enable(SCREEN_MAIN, false, NULL);
    rb->lcd_set_viewport(&vp_full);
    use_full();
    charge_font = rb->font_load(big_font_files[font_theme]);

    struct charge c = { .lvl = -1 };
    charge_read(&c);
    c.st = c.lvl >= 256 ? CH_CHARGED : CH_CHARGING;
    unsigned long t0 = NOW_US();
    bool up = false, dirty = true;
    bool armed = false;     /* the press that turned it off let go */
    bool lit_press = false; /* a button went down with the screen lit */
    bool off = false, asked = false;
    long poll = *rb->current_tick + HZ;
    for (;;)
    {
        long t = (long)((NOW_US() - t0) / 1000);
        bool moving = t < charge_len(&c);
        if (moving || dirty)
        {
            charge_frame(&c, moving ? t : charge_len(&c));
            rb->lcd_update();
            dirty = false;
        }
        boost(&up, moving);
        bool lit = rb->is_backlight_on(true);
        long b = moving ? rb->button_get(false) : rb->button_get_w_tmo(HZ);
        if (moving)
            rb->yield();
        if (!rb->button_status())
            armed = true;
        if (!rb->charger_inserted() && !asked)
        {
            /* power out: off, as it was asked to be */
            asked = true;
            rb->sys_poweroff();
        }
        if (b == SYS_POWEROFF)
        {
            if (!asked && !armed)
            {
                cancel_shutdown();  /* the same press, still held */
                continue;
            }
            off = true;
            break;
        }
        if (b & SYS_EVENT)
        {
            if (rb->default_event_handler(b) == SYS_USB_CONNECTED)
                break;
            dirty = true;
            continue;
        }
        if (b != BUTTON_NONE)
        {
            dirty = true;       /* the screen maybe asleep */
            long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
            if (base & (BUTTON_SCROLL_FWD | BUTTON_SCROLL_BACK))
                continue;       /* the wheel only lights it */
            if (!(b & (BUTTON_REL | BUTTON_REPEAT)))
                lit_press = lit;
            else if ((b & BUTTON_REL) && lit_press)
                break;
            continue;
        }
        if (TIME_AFTER(*rb->current_tick, poll))
        {
            poll = *rb->current_tick + HZ;
            int was = c.st;
            int from = c.lvl;
            rb->strlcpy(c.was, c.pct, sizeof(c.was));
            if (charge_read(&c))
            {
                if (was == CH_CHARGING && c.lvl >= 256)
                {
                    c.st = CH_CHARGED;
                    c.again = true;
                    c.from = from;
                    t0 = NOW_US();
                    rb->backlight_on();
                }
                dirty = true;
            }
        }
    }
    boost(&up, false);
    if (charge_font >= 0)
        rb->font_unload(charge_font);
    charge_font = -1;
    rb->backlight_set_timeout_plugged(rb->global_settings->backlight_timeout_plugged);
    rb->viewportmanager_theme_undo(SCREEN_MAIN, false);
    /* off: the core's way, back home if it cannot */
    if (off)
        rb->default_event_handler(SYS_POWEROFF);
}

/* the restart prompt was answered Later: the frame under it is drawn
   again, once */
bool upd_later_taken(void)
{
    bool was = upd_dirty;
    upd_dirty = false;
    return was;
}
