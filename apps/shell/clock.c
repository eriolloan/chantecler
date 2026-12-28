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

/* Time & Date: the screen that sets the clock, and the title and date it
   draws. One input in focus at a time; the values confirmed are what the
   top of the screen reads. Its own state lives here; what opens it
   calls clk_enter, the rest goes through the table of views (clk_view):
   its buttons (clk_handle), its drawing (draw_clock) and whether it
   still animates (clk_moving). */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/clock.h"
#include "shell/widgets.h"
#include "timefuncs.h"
#include "fixedpoint.h"

/* ---------- Time & Date ---------- */
/* One input in focus at the middle, the next peeking below; SELECT confirms
   it and the inputs slide up to the next, PREV / NEXT move between them
   without confirming, MENU leaves and keeps what is set. The title and the
   line under it read what was confirmed. */
enum { CI_FMT, CI_HOUR, CI_MIN, CI_MON, CI_DAY, CI_YEAR, CI_N };
#define CLK_ROW(i)      MIN(i, 3)       /* the date's three fields share a row */
#define CLK_STEP        123             /* from an input's place to the next's */
#define CLK_CX          160
#define DIAL_TOP        92              /* a dial in focus; peeking: 215 */
#define DIAL_R          48
#define T_CLK_SLIDE     320
#define T_CLK_FADE      220

static int clk_in;
static int clk_v[CI_N], clk_ok[CI_N];  /* the values, and those confirmed */
static int clk_hacc, clk_macc;          /* the dials' turns, unwrapped */
static struct tm clk_tm0;               /* the clock as it was opened */
static struct tween tw_row, tw_hour, tw_min, tw_seg, tw_field;
static int clk_fade = -1;               /* the numeral fading up, confirmed */
static unsigned long clk_fade_t0;

static const char *const clk_mon[12] = {
    "jan.", "feb.", "mar.", "apr.", "may", "june",
    "july", "aug.", "sept.", "oct.", "nov.", "dec.",
};

static int imod(int v, int m) { v %= m; return v < 0 ? v + m : v; }

static int clk_days(int mon, int year)
{
    static const signed char d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return d[mon] + (mon == 1 && leap);
}

static bool clk_moving(unsigned long now)
{
    return tw_moving(&tw_row, now) || tw_moving(&tw_hour, now)
           || tw_moving(&tw_min, now) || tw_moving(&tw_seg, now)
           || tw_moving(&tw_field, now)
           || (clk_fade >= 0 && now - clk_fade_t0 < T_CLK_FADE * 1000ul);
}

void clk_enter(void)
{
    scene_capture();        /* the transition leaves what is on screen */
    struct tm *tm = get_time();
    clk_tm0 = *tm;
    clk_v[CI_FMT] = global_settings.timeformat ? 1 : 0;
    clk_v[CI_HOUR] = clk_hacc = tm->tm_hour;
    clk_v[CI_MIN] = clk_macc = tm->tm_min;
    clk_v[CI_MON] = clampi(tm->tm_mon, 0, 11);
    clk_v[CI_YEAR] = clampi(tm->tm_year + 1900, 2000, 2099);
    clk_v[CI_DAY] = clampi(tm->tm_mday, 1, clk_days(clk_v[CI_MON], clk_v[CI_YEAR]));
    memcpy(clk_ok, clk_v, sizeof(clk_ok));
    clk_in = CI_FMT;
    clk_fade = -1;
    tw_set(&tw_row, 0);
    tw_set(&tw_hour, clk_hacc * 256);
    tw_set(&tw_min, clk_macc * 256);
    tw_set(&tw_seg, clk_v[CI_FMT] * 256);
    tw_set(&tw_field, 0);
    ui.view = V_CLOCK;
    go(TK_VIEW_OPEN, "clock open");
}

static void clk_close(void)
{
    scene_capture();
    struct tm tm = clk_tm0;
    tm.tm_hour = clk_v[CI_HOUR];
    tm.tm_min = clk_v[CI_MIN];
    tm.tm_mon = clk_v[CI_MON];
    tm.tm_mday = clk_v[CI_DAY];
    tm.tm_year = clk_v[CI_YEAR] - 1900;
    /* untouched, the clock keeps its seconds */
    if (tm.tm_hour != clk_tm0.tm_hour || tm.tm_min != clk_tm0.tm_min
        || tm.tm_mon != clk_tm0.tm_mon || tm.tm_mday != clk_tm0.tm_mday
        || tm.tm_year != clk_tm0.tm_year)
    {
        tm.tm_sec = 0;
        set_day_of_week(&tm);
        set_time(&tm);
    }
    if (global_settings.timeformat != clk_v[CI_FMT])
    {
        global_settings.timeformat = clk_v[CI_FMT];
        settings_save();
    }
    ui.view = V_NONE;
    go(TK_VIEW_CLOSE, "clock close");
}

static void clk_focus(int i)
{
    unsigned long now = NOW_US();
    if (CLK_ROW(i) == 3)
    {
        if (CLK_ROW(clk_in) == 3)
            tw_go(&tw_field, (i - CI_MON) * 256, now, T_CLK_STEP);
        else
            tw_set(&tw_field, (i - CI_MON) * 256);
    }
    if (CLK_ROW(i) != CLK_ROW(clk_in))
        tw_go(&tw_row, CLK_ROW(i) * 256, now, T_CLK_SLIDE);
    if (i == clk_fade)
        clk_fade = -1;
    clk_in = i;
}

static void clk_turn(int dir)
{
    unsigned long now = NOW_US();
    int *v = clk_v;
    switch (clk_in)
    {
        case CI_FMT:
            v[CI_FMT] = dir > 0;
            tw_go(&tw_seg, v[CI_FMT] * 256, now, T_CLK_STEP);
            break;
        case CI_HOUR:
            clk_hacc += dir;
            v[CI_HOUR] = imod(clk_hacc, 24);
            tw_go(&tw_hour, clk_hacc * 256, now, T_CLK_STEP);
            break;
        case CI_MIN:
            clk_macc += dir;
            v[CI_MIN] = imod(clk_macc, 60);
            tw_go(&tw_min, clk_macc * 256, now, T_CLK_STEP);
            break;
        case CI_MON:
            v[CI_MON] = imod(v[CI_MON] + dir, 12);
            break;
        case CI_DAY:
            v[CI_DAY] = 1 + imod(v[CI_DAY] - 1 + dir, clk_days(v[CI_MON], v[CI_YEAR]));
            break;
        default:
            v[CI_YEAR] = 2000 + imod(v[CI_YEAR] - 2000 + dir, 100);
            break;
    }
    v[CI_DAY] = MIN(v[CI_DAY], clk_days(v[CI_MON], v[CI_YEAR]));
}

/* the wheel, SELECT, PREV / NEXT and a short MENU are the screen's */
static bool clk_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rep = b & BUTTON_REPEAT, rel = b & BUTTON_REL;
    switch (base)
    {
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
            if (!rel)
                clk_turn(base == BUTTON_SCROLL_FWD ? 1 : -1);
            return true;
        case BUTTON_SELECT:
            if (rel || rep)
                return true;
            clk_ok[clk_in] = clk_v[clk_in];
            if (clk_in >= CI_MON)       /* a day can follow its month */
                memcpy(&clk_ok[CI_MON], &clk_v[CI_MON], 3 * sizeof(int));
            if (clk_in == CI_HOUR || clk_in == CI_MIN)
            {
                clk_fade = clk_in;
                clk_fade_t0 = NOW_US();
            }
            if (clk_in == CI_YEAR)
                clk_close();
            else
                clk_focus(clk_in + 1);
            return true;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            if (!rel)
                clk_focus(imod(clk_in + (base == BUTTON_RIGHT ? 1 : -1), CI_N));
            return true;
        case BUTTON_MENU:
            if (!rel || menu_long)
                return false;       /* held: the quick screen */
            clk_close();
            return true;
    }
    return false;
}

/* a ray of the dial at deg, from r0 to r1 (1/64 px) */
static void dial_ray(int cx, int cy, int deg, int r0, int r1, int hw, unsigned c, int alpha)
{
    long s = fp14_sin(deg), k = fp14_cos(deg);
    capsule(cx * 64 + (int)(s * r0 >> 14), cy * 64 - (int)(k * r0 >> 14),
            cx * 64 + (int)(s * r1 >> 14), cy * 64 - (int)(k * r1 >> 14), hw, c, alpha);
}

/* twelve ticks; the hour dial's swell around pos (1/256 of a tick), the
   minute dial's stay still over a bar that turns with the value */
static void draw_dial(int cx, int cy, bool hours, int pos, unsigned c, int act, int alpha)
{
    if (!hours)
    {
        int deg = (int)((long)pos * 6 / 256);
        dial_ray(cx, cy, imod(deg, 360), 31 * 64 + 38, 54 * 64 + 26, 154,
                 c, alpha * lerp(128, 192, act) / 256);
    }
    for (int k = 0; k < 12; k++)
    {
        int s = 0;
        if (hours)
        {
            /* the distance to the value, in 1/256 of a tick, around */
            int d = imod(k * 256 - pos, 12 * 256);
            d = MIN(d, 12 * 256 - d);
            /* (1 - d^2 / 2.35)^2: a third at the next tick, none at 1.5 */
            int q = 256 - (int)((long)d * d / 256 * 256 / 602);
            s = q > 0 ? q * q / 256 : 0;
        }
        dial_ray(cx, cy, k * 30, lerp(37 * 64 + 38, 34 * 64, s),
                 lerp(47 * 64 + 38, 56 * 64 + 38, s), lerp(64, 160, s), c, alpha);
    }
}

/* the numeral in a dial; one confirmed fades up out of it */
static void dial_num(int cx, int cy, int which, const char *s, const char *sub, int alpha)
{
    int y = cy + 3 - font_h[F_TITLE] / 2;
    if (clk_fade == which)
    {
        int p = clampi((int)((NOW_US() - clk_fade_t0) / 1000) * 256 / T_CLK_FADE, 0, 256);
        alpha = alpha * (256 - p) / 256;
        y -= 14 * ease(p) / 256;
    }
    if (alpha <= 0)
        return;
    if (sub)
        y -= 6;
    text(cx - text_w(s, F_TITLE) / 2, y, s, F_TITLE, mix(C_BG, C_FG, alpha));
    if (sub)
        text(cx - text_w(sub, F_CAP) / 2, y + font_h[F_TITLE] - 8, sub, F_CAP,
             mix(C_BG, C_MUTED, alpha));
}

/* the place of an input r rows from the one in focus (1/256), its alpha */
static int clk_y(int r, int at, int peek, int *alpha)
{
    if (r < 0)
    {
        *alpha = clampi(256 + 2 * r, 0, 256);
        return at + CLK_STEP * r / 256;
    }
    *alpha = clampi(768 - 2 * r, 0, 256);   /* whole while it peeks */
    if (r <= 256)
        return lerp(at, peek, r);
    return peek + CLK_STEP * (r - 256) / 256;
}

static void draw_clock(int dx, int alpha)
{
    char t[24], d[24];
    unsigned long now = NOW_US();
    int h = clk_ok[CI_HOUR];
    if (clk_ok[CI_FMT])
        snprintf(t, sizeof(t), "%d:%02d %s", (h + 11) % 12 + 1, clk_ok[CI_MIN],
                     h < 12 ? "AM" : "PM");
    else
        snprintf(t, sizeof(t), "%02d:%02d", h, clk_ok[CI_MIN]);
    snprintf(d, sizeof(d), "%s %d, %d", clk_mon[clk_ok[CI_MON]], clk_ok[CI_DAY],
                 clk_ok[CI_YEAR]);
    text_a(HOME_X + dx, TITLE_Y, t, F_TITLE, C_FG, alpha);
    text_a(HOME_X + dx, HDR_Y, d, F_SUB, C_MUTED, alpha);

    int row = tw_at(&tw_row, now);
    for (int i = 0; i < 4; i++)
    {
        int r = i * 256 - row, a;
        if (r <= -256 || r >= 512)
            continue;
        int act = 256 - clampi(r < 0 ? -r : r, 0, 256);
        unsigned ink = mix(C_MUTED, C_ACCENT, act);
        unsigned line = mix(C_MUTED, C_LINE, act);  /* the dials' thin strokes */
        if (i == 0)
        {
            /* 24h | AM/PM: the choice's box slides between the halves */
            int y = clk_y(r, 135, 215, &a);
            a = a * alpha / 256;
            static const char *const lab[2] = { "24h", "AM/PM" };
            w_seg(HOME_X + dx, y, LCD_WIDTH - 2 * HOME_X, lab, 2, tw_at(&tw_seg, now),
                  clk_v[CI_FMT], act, a);
        }
        else if (i < 3)
        {
            int y = clk_y(r, DIAL_TOP, 215, &a);
            a = a * alpha / 256;
            int cy = y + DIAL_R;
            bool hours = i == 1;
            draw_dial(CLK_CX + dx, cy, hours, tw_at(hours ? &tw_hour : &tw_min, now),
                      mix(C_BG, line, a), act, 256);
            int na = act * a / 256;
            char s[4];
            if (hours && clk_v[CI_FMT])
            {
                snprintf(s, sizeof(s), "%d", (clk_v[CI_HOUR] + 11) % 12 + 1);
                dial_num(CLK_CX + dx, cy, CI_HOUR, s, clk_v[CI_HOUR] < 12 ? "AM" : "PM", na);
            }
            else
            {
                snprintf(s, sizeof(s), "%02d", hours ? clk_v[CI_HOUR] : clk_v[CI_MIN]);
                dial_num(CLK_CX + dx, cy, i, s, NULL, na);
            }
        }
        else
        {
            /* month, day, year: the field in focus in the accent, between
               two chevrons */
            int y = clk_y(r, 125, 218, &a);
            a = a * alpha / 256;
            char f[3][8];
            strlcpy(f[0], clk_mon[clk_v[CI_MON]], sizeof(f[0]));
            snprintf(f[1], sizeof(f[1]), "%d", clk_v[CI_DAY]);
            snprintf(f[2], sizeof(f[2]), "%d", clk_v[CI_YEAR]);
            static const char *const gap[3] = { "  ", ",  ", "" };
            int fw[3], cx[3], tw = 0;
            for (int k = 0; k < 3; k++)
            {
                fw[k] = text_w(f[k], F_TITLE);
                tw += fw[k] + text_w(gap[k], F_TITLE);
            }
            int x = CLK_CX + dx - tw / 2;
            int foc = CLK_ROW(clk_in) == 3 ? clk_in - CI_MON : -1;
            unsigned rest = mix(C_MUTED, mix(C_BG, C_FG, 192), act);
            for (int k = 0; k < 3; k++)
            {
                cx[k] = x + fw[k] / 2;
                if (k == foc && C_LINE != C_ACCENT)
                {
                    /* an accent too pale to be ink: the field on it */
                    fill_r(x - 6, y + 2, fw[k] + 12, font_h[F_TITLE] - 2, met->radius,
                           C_ACCENT, a * act / 256);
                    text(x, y, f[k], F_TITLE, mix(C_BG, mix(rest, C_ONSEL, act), a));
                }
                else
                    text(x, y, f[k], F_TITLE, mix(C_BG, k == foc ? ink : rest, a));
                x += fw[k];
                text(x, y, gap[k], F_TITLE, mix(C_BG, rest, a));
                x += text_w(gap[k], F_TITLE);
            }
            if (foc >= 0 && act)
            {
                int fp = tw_at(&tw_field, now), k0 = clampi(fp >> 8, 0, 2);
                int k1 = MIN(k0 + 1, 2), chx = lerp(cx[k0], cx[k1], fp & 255);
                unsigned ch = mix(C_BG, C_MUTED, a * act / 256);
                int ty = y + 2 + font_h[F_TITLE] / 2;
                for (int j = 0; j < 7; j++)
                {
                    fill(chx - j, ty - 38 + j, 2 * j + 1, 1, ch);
                    fill(chx - j, ty + 37 - j, 2 * j + 1, 1, ch);
                }
            }
        }
    }
}

const struct view clk_view = {
    .handle = clk_handle,
    .draw = draw_clock,
    .moving = clk_moving,
};
