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

/* The Equalizer: five bands, a preset or Custom's own gains. The screen
   owns its state and writes the core's settings through eq_set(); what
   opens it calls eq_enter, the rest goes through the table of views
   (eq_view). */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/eq.h"
#include "shell/stats.h"
#include "shell/widgets.h"

/* ---------- Equalizer ---------- */
/* five bands on the core's first five, a preset or Custom's own gains; the
   precut follows the highest gain so nothing clips. The core's bands and
   their menus stay as they were for whoever wants ten */
#define EQ_N            5
#define EQ_MAXDB        12
#define T_EQ_MOVE       200
#define T_EQ_SUB        260
enum { EP_OFF, EP_BASS, EP_TREBLE, EP_VOCAL, EP_LOUD, EP_CUSTOM, EP_N };
static const char *const ep_name[EP_N] = {
    "Off", "Bass Boost", "Treble Boost", "Vocal", "Loudness", "Custom",
};
static const signed char ep_gain[EP_CUSTOM][EQ_N] = {
    { 0, 0, 0, 0, 0 }, { 6, 4, 0, 0, 0 }, { 0, 0, 0, 3, 6 },
    { -2, 0, 4, 3, 0 }, { 6, 2, -1, 1, 5 },
};
static const short eq_hz[EQ_N] = { 60, 250, 1000, 4000, 12000 };
static const char *const eq_lab[EQ_N] = { "60", "250", "1k", "4k", "12k" };
static const char *const eq_hzs[EQ_N] = { "60 Hz", "250 Hz", "1 kHz", "4 kHz", "12 kHz" };

static struct {
    int sel;                    /* the preset in focus */
    bool custom;                /* Custom open */
    int band;                   /* its band in focus */
    int g[EQ_N];                /* Custom's gains */
    struct tween curve[EQ_N];   /* what the curve and knobs show, dB * 256 */
    struct tween scroll, sub;   /* the list's offset, px; Custom's share */
    /* opened from the quick screen's Audio Effects: what was under it,
       back as it was when the view closes */
    bool from_qs, np, q, home;
    int view;
} eq;

/* Custom's gains, five bits a band */
static void eq_custom_get(int g[EQ_N])
{
    unsigned v = global_settings.shell_eq_custom;
    for (int i = 0; i < EQ_N; i++)
    {
        int f = (v >> (5 * i)) & 31;
        g[i] = f & 16 ? f - 32 : f;
    }
}

static void eq_custom_put(const int g[EQ_N])
{
    unsigned v = 0;
    for (int i = 0; i < EQ_N; i++)
        v |= (unsigned)(g[i] & 31) << (5 * i);
    global_settings.shell_eq_custom = v;
}

static void eq_gains(int p, int g[EQ_N])
{
    if (p == EP_CUSTOM)
        eq_custom_get(g);
    else
        for (int i = 0; i < EQ_N; i++)
            g[i] = ep_gain[p][i];
}

/* the preset the core's settings are; Custom when they are none */
static int eq_current(void)
{
    const struct user_settings *gs = &global_settings;
    if (!gs->eq_enabled)
        return EP_OFF;
    for (int p = EP_BASS; p < EP_CUSTOM; p++)
    {
        int i = 0;
        for (; i < EQ_NUM_BANDS; i++)
        {
            const struct eq_band_setting *b = &gs->eq_band_settings[i];
            if (b->gain != (i < EQ_N ? ep_gain[p][i] * 10 : 0)
                || (i < EQ_N && b->cutoff != eq_hz[i]))
                break;
        }
        if (i == EQ_NUM_BANDS)
            return p;
    }
    return EP_CUSTOM;
}

const char *eq_name(void)
{
    return ep_name[eq_current()];
}

/* the gains to the core, heard at once; the bands past five go quiet */
static void eq_set(const int g[EQ_N])
{
    struct user_settings *gs = &global_settings;
    int top = 0;
    for (int i = 0; i < EQ_NUM_BANDS; i++)
    {
        struct eq_band_setting *b = &gs->eq_band_settings[i];
        if (i < EQ_N)
        {
            b->type = !i ? EQ_FILTER_LOW_SHELF
                    : i == EQ_N - 1 ? EQ_FILTER_HIGH_SHELF : EQ_FILTER_PEAK;
            b->cutoff = eq_hz[i];
            b->q = 7;
            b->gain = g[i] * 10;
            top = MAX(top, b->gain);
        }
        else
            b->gain = 0;
    }
    gs->eq_precut = top;
    gs->eq_enabled = true;
    dsp_eq_enable(true);
    dsp_set_eq_precut(top);
    makeup_to(dsp_makeup());
    for (int i = 0; i < EQ_NUM_BANDS; i++)
        dsp_set_eq_coefs(i, &gs->eq_band_settings[i]);
}

/* the curve's place, by theme; the list under it */
static const short eq_cy[3] = { 74, 84, 72 };
#define EQ_CH           48
#define EQ_LIST_Y       (eq_cy[clampi(global_settings.shell_theme, 0, 2)] + EQ_CH + 10)

/* the list's offset that keeps a row above the one in focus; the last row
   stops 8 px over the bottom */
static int eq_scroll_for(int sel)
{
    int content = EP_N * ROW_H + ROW_SEL_H - ROW_H + 8;
    int room = LCD_HEIGHT - EQ_LIST_Y;
    return clampi((sel - 1) * ROW_H, 0, MAX(content - room, 0));
}

/* the curve to the preset in focus, the list after it */
static void eq_aim(unsigned long now)
{
    int g[EQ_N];
    if (eq.sel == EP_CUSTOM)
        memcpy(g, eq.g, sizeof(g));
    else
        eq_gains(eq.sel, g);
    for (int i = 0; i < EQ_N; i++)
        tw_go(&eq.curve[i], g[i] * 256, now, T_EQ_MOVE);
    tw_go(&eq.scroll, eq_scroll_for(eq.sel), now, T_EQ_MOVE);
}

static bool eq_moving(unsigned long now)
{
    bool m = tw_moving(&eq.scroll, now) || tw_moving(&eq.sub, now);
    for (int i = 0; i < EQ_N; i++)
        m |= tw_moving(&eq.curve[i], now);
    return m;
}

/* the view, over what the caller has just captured */
static void eq_open(void)
{
    eq.sel = eq_current();
    eq.custom = false;
    eq_custom_get(eq.g);
    int g[EQ_N];
    eq_gains(eq.sel, g);
    for (int i = 0; i < EQ_N; i++)
        tw_set(&eq.curve[i], g[i] * 256);
    tw_set(&eq.scroll, eq_scroll_for(eq.sel));
    tw_set(&eq.sub, 0);
    ui.view = V_EQ;
    go(TK_VIEW_OPEN, "eq open");
}

void eq_enter(void)
{
    scene_capture();
    eq.from_qs = false;
    eq_open();
}

static void eq_close(void)
{
    scene_capture();
    if (eq.from_qs)
    {
        /* back to the quick screen's Audio Effects, over what it was over */
        ui.view = eq.view;
        ui.np_open = eq.np;
        ui.q_open = eq.q;
        ui.home_on = eq.home;
        ui.qs_open = true;
        ui.qs_page = 1;
        ui.qs_sel = 0;
        eq.from_qs = false;
    }
    else
        ui.view = V_NONE;
    go(TK_VIEW_CLOSE, "eq close");
}

/* Custom: its gains heard as they are set, kept as it closes */
static void eq_custom_open(bool open)
{
    unsigned long now = NOW_US();
    if (open)
    {
        eq_custom_get(eq.g);
        eq_set(eq.g);
    }
    else
    {
        eq_custom_put(eq.g);
        settings_save();
    }
    eq.custom = open;
    tw_go(&eq.sub, open ? 256 : 0, now, T_EQ_SUB);
    eq_aim(now);
    session_mark(open ? "eq custom" : "eq list");
}

/* the wheel, SELECT, PREV / NEXT and a short MENU are the screen's */
static bool eq_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rel = b & BUTTON_REL, rep = b & BUTTON_REPEAT;
    unsigned long now = NOW_US();
    switch (base)
    {
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
        {
            if (rel)
                return true;
            int dir = base == BUTTON_SCROLL_FWD ? 1 : -1;
            if (eq.custom)
            {
                int v = clampi(eq.g[eq.band] + dir, -EQ_MAXDB, EQ_MAXDB);
                if (v != eq.g[eq.band])
                {
                    eq.g[eq.band] = v;
                    tick();
                    eq_set(eq.g);
                    tw_go(&eq.curve[eq.band], v * 256, now, T_EQ_MOVE);
                }
            }
            else
            {
                int s = clampi(eq.sel + dir, 0, EP_N - 1);
                if (s != eq.sel)
                {
                    eq.sel = s;
                    tick();
                    eq_aim(now);
                }
            }
            return true;
        }
        case BUTTON_SELECT:
            if (rel || rep)
                return true;
            if (eq.custom)
                eq_custom_open(false);
            else if (eq.sel == EP_CUSTOM)
                eq_custom_open(true);
            else
            {
                if (eq.sel == EP_OFF)
                {
                    global_settings.eq_enabled = false;
                    dsp_eq_enable(false);
                    makeup_to(dsp_makeup());
                }
                else
                {
                    int g[EQ_N];
                    eq_gains(eq.sel, g);
                    eq_set(g);
                }
                settings_save();
                session_mark("eq preset");
            }
            return true;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            if (!rel && eq.custom)
            {
                int k = clampi(eq.band + (base == BUTTON_RIGHT ? 1 : -1), 0, EQ_N - 1);
                if (k != eq.band)
                {
                    eq.band = k;
                    tick();
                }
            }
            return true;
        case BUTTON_MENU:
            if (!rel || menu_long)
                return false;       /* held: the quick screen */
            if (eq.custom)
                eq_custom_open(false);
            else
                eq_close();
            return true;
    }
    return false;
}

/* a mark of the curve's: a dot where it is round, a square elsewhere */
static void eq_mark(int x, int y, unsigned c, int alpha)
{
    int r = met->radius ? 4 : 0;
    fill_r(x - 4, y - 4, 8, 8, r, c, alpha);
    fill_r(x - 2, y - 2, 4, 4, r / 2, C_BG, alpha);
}

/* the list of presets under the curve of the one in focus */
static void draw_eq_list(int dx, int alpha)
{
    unsigned long now = NOW_US();
    int cy = eq_cy[clampi(global_settings.shell_theme, 0, 2)], mid = cy + EQ_CH / 2;
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    unsigned acc = C_ACCENT;

    text_a(x0, TITLE_Y, "Equalizer", F_TITLE, C_FG, alpha);

    /* the curve: Catmull-Rom through the bands, 3 px a dB, in 1/64 px;
       its axis the text's colour at 1/8, over what is under it */
    fill_a(x0, mid, W, 1, C_FG, alpha / 8);
    int px[EQ_N], py[EQ_N];
    for (int i = 0; i < EQ_N; i++)
    {
        int v = clampi(tw_at(&eq.curve[i], now), -10 * 256, 10 * 256);
        px[i] = (x0 + 8 + (W - 16) * i / (EQ_N - 1)) * 64;
        py[i] = mid * 64 - v * 3 / 4;
    }
    int lx = px[0], ly = py[0];
    for (int i = 0; i < EQ_N - 1; i++)
    {
        int p0 = py[MAX(i - 1, 0)], p1 = py[i], p2 = py[i + 1], p3 = py[MIN(i + 2, EQ_N - 1)];
        for (int s = 1; s <= 12; s++)
        {
            /* t in 1/12 */
            long t = s, t2 = t * t, t3 = t2 * t;
            long y = (2L * p1 * 1728 + (p2 - p0) * t * 144 + (2L * p0 - 5L * p1 + 4L * p2 - p3) * t2 * 12
                      + (3L * p1 - p0 - 3L * p2 + p3) * t3) / 3456;
            int x = px[i] + (px[i + 1] - px[i]) * s / 12;
            capsule(lx, ly, x, (int)y, 96, acc, alpha);
            lx = x;
            ly = (int)y;
        }
    }
    for (int i = 0; i < EQ_N; i++)
        eq_mark(px[i] / 64, (py[i] + 32) / 64, acc, alpha);

    /* the presets, the active one checked; rows leaving the top fade */
    int on = eq_current(), top = EQ_LIST_Y;
    int y = top - tw_at(&eq.scroll, now);
    for (int k = 0; k < EP_N && y < LCD_HEIGHT; k++)
    {
        bool sel = k == eq.sel;
        int h = sel ? ROW_SEL_H : ROW_H;
        int ra = alpha * clampi((y - (top - ROW_H)) * 256 / ROW_H, 0, 256) / 256;
        if (ra > 0)
        {
            unsigned ink = sel ? C_ONSEL : C_FG;
            if (sel)
                fill_r(x0 - 4, y, W + 8, h, met->radius, C_SEL, ra);
            /* at an opacity: opened from the quick screen, the view comes
               in over Now Playing's cover */
            int ty = y + (h - font_h[F_LIST]) / 2, xr = x0 + W - (sel ? 4 : 0);
            text_a(x0 + (sel ? SEL_INDENT : 0), ty, ep_name[k], sel ? F_LISTB : F_LIST,
                   ink, ra);
            if (k == EP_CUSTOM)
            {
                xr -= text_w(">", F_LIST);
                text_a(xr, ty, ">", F_LIST, ink, ra);
                xr -= 8;
            }
            if (k == on)
                w_check(xr - CHECK_W, y + h / 2, sel ? C_ONSEL : acc, ra);
        }
        y += h;
    }
}

/* Custom: five sliders, the one in focus the accent's */
static void draw_eq_custom(int dx, int alpha)
{
    unsigned long now = NOW_US();
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    bool round = met->radius;
    int top = HDR_Y + 36, bot = 196, mid = (top + bot) / 2, half = (bot - top) / 2;
    int tw = round ? 6 : 4;
    unsigned soft = mix(C_BG, C_MUTED, 180);
    char s[32];

    text_a(x0, TITLE_Y, "Custom", F_TITLE, C_FG, alpha);
    int g = eq.g[eq.band];
    snprintf(s, sizeof(s), "%s · %s%d dB", eq_hzs[eq.band], g > 0 ? "+" : "", g);
    text_a(x0, HDR_Y, s, F_SUB, C_MUTED, alpha);

    /* the centre line, the text's colour at 1/8, over what is under it */
    for (int x = 0; x < W; x += 5)
        fill_a(x0 + x, mid, 2, 1, C_FG, alpha / 8);
    for (int i = 0; i < EQ_N; i++)
    {
        bool f = i == eq.band;
        unsigned col = f ? C_ACCENT : soft;
        int cx = x0 + W * (2 * i + 1) / (2 * EQ_N);
        int y = mid - tw_at(&eq.curve[i], now) * half / (EQ_MAXDB * 256);
        /* the track the settings' sliders have */
        fill_r(cx - tw / 2, top, tw, bot - top, round ? tw / 2 : 0, C_SURFACE, alpha);
        if (y != mid)
            fill_a(cx - tw / 2, MIN(y, mid), tw, MAX(y - mid, mid - y), col, alpha);
        if (round)
        {
            int d = f ? 16 : 12;
            fill_r(cx - d / 2, y - d / 2, d, d, d / 2, col, alpha);
        }
        else
        {
            int kw = f ? 28 : 22, kh = f ? 10 : 8;
            fill_a(cx - kw / 2, y - kh / 2, kw, kh, col, alpha);
        }
        /* at an opacity: going back, the list's last row passes under */
        text_a(cx - text_w(eq_lab[i], F_SUB) / 2, bot + 8, eq_lab[i], F_SUB,
               f ? C_FG : C_MUTED, alpha);
    }
}

static void draw_eq(int dx, int alpha)
{
    int p = tw_at(&eq.sub, NOW_US());
    if (p < 256)
        draw_eq_list(dx - 24 * p / 256, alpha * (256 - p) / 256);
    if (p > 0)
        draw_eq_custom(dx + 24 * (256 - p) / 256, alpha * p / 256);
}

/* opened from the quick screen's Audio Effects: what was under the quick
   screen is remembered here, and comes back as the view closes */
void eq_enter_from_qs(bool np, bool q, bool home, int view)
{
    eq.from_qs = true;
    eq.np = np;
    eq.q = q;
    eq.home = home;
    eq.view = view;
    eq_open();
}

const struct view eq_view = {
    .handle = eq_handle,
    .draw = draw_eq,
    .moving = eq_moving,
};
