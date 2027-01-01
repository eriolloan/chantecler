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

/* The keyboard: a ring of keys around the text, laid out as the click
   wheel is. The screen owns the text being typed and the thumb's
   position; what needs a name opens it (kb_open), the rest goes through
   the table of views (kb_view): its buttons, its drawing, and a pass
   that steps its held buttons and follows the wheel. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/keyboard.h"
#include "shell/widgets.h"
#include "fixedpoint.h"
#include "shell/toast_art.h"    /* the keyboard's marks */

/* ---------- keyboard ---------- */
/* A ring of 29 keys around the text, laid out as the click wheel is: the
   thumb on the wheel lights the key under it, and a click anywhere on the
   wheel or SELECT types it. At 12 o'clock the next ring (ABC, abc, 123),
   space at 1, delete at 11, the 26 characters round the rest. Held, the
   wheel's buttons act on what their marks inside the ring show: MENU
   cancels, PLAY finishes, PREV / NEXT move the cursor. */
#define KB_CX       160
#define KB_CY       130
#define KB_RO       107     /* the ring's outer and inner radii */
#define KB_RI       81
#define KB_RM       ((KB_RO + KB_RI) / 2)
#define KB_N        29
#define KB_TOGGLE   0
#define KB_SPACE    1
#define KB_DEL      (KB_N - 1)
#define KB_SPW      160     /* a special key's width, tenths of a degree */
#define KB_CW       120     /* a character's */
#define KB_TEXT_W   124     /* the text's room, between the cursor's marks */
#define KB_MARK_D   58      /* the marks' distance from the centre */
#define T_KB_HOLD   600     /* ms a held button takes to act */
#define T_KB_STEP   120     /* ms between two cursor steps, held on */
#define T_KB_LIFT   150     /* ms: a key lit this late before the thumb
                               lifted was slid onto on the way */
enum { KR_UPPER, KR_LOWER, KR_OTHER, KR_N };
/* 123's: digits, what a file's name may hold, é è à ç */
static const char *const kb_other[KB_N - 3] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    ".", ",", "-", "'", "!", "&", "(", ")", "+", "_", "#", "@",
    "\xc3\xa9", "\xc3\xa8", "\xc3\xa0", "\xc3\xa7",
};
static const char *const kb_next_ring[KR_N] = { "abc", "123", "ABC" };

static struct {
    char s[KB_MAX + 1];
    int len, cur;           /* bytes */
    bool presel;            /* the proposed text, which typing replaces */
    int ring, hl;           /* the ring shown, the key lit */
    int hl_prev;            /* the key lit before, since hl_t */
    unsigned long hl_t;
    bool touched;           /* the thumb on the wheel */
    bool typed;             /* a key typed since it came down */
    long down;              /* a wheel button pressed, not yet let go */
    int down_key;           /* the key lit as it went down */
    unsigned long down_t, step_t;
    bool fired;             /* held long enough: it acted */
    long swallow;           /* the button that closed the keyboard, until let go */
    const char *title;
    bool (*done)(const char *s);    /* false: the keyboard stays */
} kb;

/* a key's middle and half its width, tenths of a degree clockwise from
   12 o'clock */
static int kb_mid(int k)
{
    if (k == KB_TOGGLE)
        return 0;
    if (k == KB_SPACE)
        return KB_SPW;
    if (k == KB_DEL)
        return 3600 - KB_SPW;
    return 3 * KB_SPW / 2 + KB_CW / 2 + (k - 2) * KB_CW;
}

static int kb_half(int k)
{
    return (k == KB_TOGGLE || k == KB_SPACE || k == KB_DEL ? KB_SPW : KB_CW) / 2;
}

#ifdef HAVE_WHEEL_POSITION
static int kb_key_at(int a)
{
    if (a < KB_SPW / 2 || a >= 3600 - KB_SPW / 2)
        return KB_TOGGLE;
    if (a < 3 * KB_SPW / 2)
        return KB_SPACE;
    if (a >= 3600 - 3 * KB_SPW / 2)
        return KB_DEL;
    return clampi(2 + (a - 3 * KB_SPW / 2) / KB_CW, 2, KB_DEL - 1);
}

static int kb_adist(int a, int b)
{
    int d = ((a - b) % 3600 + 3600) % 3600;
    return d > 1800 ? 3600 - d : d;
}
#endif

/* key k's text on the ring shown; buf holds a letter */
static const char *kb_key_text(int k, char *buf)
{
    if (kb.ring == KR_OTHER)
        return kb_other[k - 2];
    buf[0] = (kb.ring == KR_UPPER ? 'A' : 'a') + k - 2;
    buf[1] = '\0';
    return buf;
}

/* the angle of (x, y), y down, tenths of a degree clockwise from 12
   o'clock; atan by a quadratic, 0.1 degree off at most */
static int kb_angle(int x, int y)
{
    int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    bool flat = ax > ay;
    int t = flat ? (ay << 12) / ax : (ax << 12) / ay;   /* 0..4096 */
    int u = t * (4096 - t) >> 12, v = 1402 + (380 * t >> 12);
    int a = ((4500 * t + u * v) >> 12) / 10;           /* from the nearer axis */
    if (flat)
        a = 900 - a;                                   /* from the vertical */
    if (x >= 0)
        return y < 0 ? a : 1800 - a;
    return y < 0 ? (3600 - a) % 3600 : 1800 + a;
}

/* a ring's arc: angles a0 to a1 clockwise (equal: all round), radii in px */
struct kb_arc { int a0, a1, ro, ri; unsigned c; };

/* arcs over each other, each pixel covered as much as it is: across the
   ring by its distance from the centre, along it by its angle */
static void kb_arcs(int cx, int cy, const struct kb_arc *l, int n)
{
    int ro = 0, ri = 1 << 14;
    /* the box the arcs can touch: a full circle is its own, a span is
       sampled along both edges, margins for the soft ends (the device
       pays every scanned pixel: the lit key's narrow arc must not walk
       the whole ring, relevé du 01/01, quatrième branchement) */
    int bx0 = 1 << 14, bx1 = -(1 << 14), by0 = 1 << 14, by1 = -(1 << 14);
    for (int i = 0; i < n; i++)
    {
        ro = MAX(ro, l[i].ro);
        ri = MIN(ri, l[i].ri);
        if (l[i].a0 == l[i].a1)
        {
            bx0 = MIN(bx0, -l[i].ro - 1); bx1 = MAX(bx1, l[i].ro);
            by0 = MIN(by0, -l[i].ro - 1); by1 = MAX(by1, l[i].ro);
            continue;
        }
        int span = (l[i].a1 - l[i].a0 + 3600) % 3600 + 16;
        int R = l[i].ro + 2, r = MAX(l[i].ri - 2, 0);
        for (int t = 0; t <= 8; t++)
        {
            int dg = ((l[i].a0 - 8 + span * t / 8) % 3600 + 3600) % 3600 / 10;
            int sx = fp14_sin(dg), sy = -fp14_cos(dg);
            bx0 = MIN(bx0, MIN(R * sx, r * sx) >> 14);
            bx1 = MAX(bx1, MAX(R * sx, r * sx) >> 14);
            by0 = MIN(by0, MIN(R * sy, r * sy) >> 14);
            by1 = MAX(by1, MAX(R * sy, r * sy) >> 14);
        }
    }
    bx0 -= 3; bx1 += 3; by0 -= 3; by1 += 3;
    uint32_t sp[4];
    for (int i = 0; i < n && i < 4; i++)
        sp[i] = spread(l[i].c);
    for (int y = MAX(cy + by0, 0); y <= MIN(cy + by1, LCD_HEIGHT - 1); y++)
    {
        /* half pixels from the centre, which sits on a pixel corner */
        int dy = 2 * (y - cy) + 1;
        int out = (2 * ro + 2) * (2 * ro + 2) - dy * dy;
        if (out <= 0)
            continue;
        int xo = (isqrt(out) + 1) / 2;
        int in = (2 * ri - 2) * (2 * ri - 2) - dy * dy;
        int xi = in > 0 ? isqrt(in) / 2 - 1 : -1;
        fb_data *row = fb + y * fb_stride;
        int xl = MAX(MAX(cx - xo - 1, cx + bx0), 0);
        int xr = MIN(MIN(cx + xo, cx + bx1), LCD_WIDTH - 1);
        for (int x = xl; x <= xr; x++)
        {
            int dx = 2 * (x - cx) + 1;
            if (xi > 0 && (dx < 0 ? -dx : dx) < 2 * xi)
                continue;
            int d2 = dx * dx + dy * dy, a = -1;
            for (int i = 0; i < n && i < 4; i++)
            {
                const struct kb_arc *k = &l[i];
                /* 32nds covered: 16 on the edge, a pixel's 32 across it */
                int co = 16 - 4 * (d2 - 4 * k->ro * k->ro) / k->ro;
                int ci = 16 + 4 * (d2 - 4 * k->ri * k->ri) / k->ri;
                int cov = clampi(MIN(co, ci), 0, 32);
                if (!cov)
                    continue;
                if (k->a0 != k->a1)
                {
                    if (a < 0)
                        a = kb_angle(dx, dy);
                    int span = (k->a1 - k->a0 + 3600) % 3600;
                    int u = (a - k->a0 + 3600) % 3600;
                    /* tenths of a degree inside the nearer end, out < 0 */
                    int e = u <= span ? MIN(u, span - u) : -MIN(u - span, 3600 - u);
                    /* to 32nds of a pixel at the ring's middle */
                    int ca = clampi(16 + e * (k->ro + k->ri) * 28 / 1000, 0, 32);
                    cov = cov * ca / 32;
                    if (!cov)
                        continue;
                }
                put_px(row + x, sp[i], cov);
            }
        }
    }
}

static void kb_glyph(int x, int y, const char *s, int f, unsigned c)
{
    int w, h;
    font_getstringsize((const unsigned char *)s, &w, &h, fonts[f]);
    screen_helper_setfont(fonts[f]);
    lcd_set_foreground(c);
    lcd_putsxy(x - w / 2, y - h / 2, (const unsigned char *)s);
}

static void kb_mask(int x, int y, int w, int h, const unsigned char *m, unsigned c, int vis)
{
    paint_mask(x - w / 2, y - h / 2, w, h, m, c, vis);
}

static bool kb_has_text(void)
{
    for (int i = 0; i < kb.len; i++)
        if (kb.s[i] != ' ')
            return true;
    return false;
}

/* The ring's passive coat and the special keys' paler span never move,
   and kb_arcs over the whole ring is the dearest drawing the interface
   does (a third of a second unboosted, measured on the device, relevé
   du 01/01): their coverage is computed once, at boot, with kb_arcs's
   own arithmetic — the blit lays the same put_px calls in the same
   order, to the pixel. The span only lives in a small box at the top
   of the ring. Only the lit key's arc is computed each frame. */
#define KB_BOX  (2 * (KB_RO + 1))
/* the span reaches KB_RO+1 px at ±3*KB_SPW/2 tenths (±24°): its box */
#define KB_SB_W 100
#define KB_SB_X ((KB_BOX - KB_SB_W) / 2)
#define KB_SB_H 40
static unsigned char kb_cov[KB_BOX * KB_BOX];
static unsigned char kb_cov_sp[KB_SB_H * KB_SB_W];

void kb_init(void)
{
    const int a0 = 3600 - 3 * KB_SPW / 2, span = 3 * KB_SPW;
    for (int iy = 0; iy < KB_BOX; iy++)
    {
        int dy = 2 * (iy - KB_RO - 1) + 1;
        unsigned char *row = kb_cov + iy * KB_BOX;
        for (int ix = 0; ix < KB_BOX; ix++)
        {
            int dx = 2 * (ix - KB_RO - 1) + 1;
            int d2 = dx * dx + dy * dy;
            /* 32nds covered, as kb_arcs counts them */
            int co = 16 - 4 * (d2 - 4 * KB_RO * KB_RO) / KB_RO;
            int ci = 16 + 4 * (d2 - 4 * KB_RI * KB_RI) / KB_RI;
            int cp = clampi(MIN(co, ci), 0, 32);
            row[ix] = cp;
            if (!cp || iy >= KB_SB_H
                    || ix < KB_SB_X || ix >= KB_SB_X + KB_SB_W)
                continue;
            int u = (kb_angle(dx, dy) - a0 + 3600) % 3600;
            int e = u <= span ? MIN(u, span - u) : -MIN(u - span, 3600 - u);
            int ca = clampi(16 + e * (KB_RO + KB_RI) * 28 / 1000, 0, 32);
            kb_cov_sp[iy * KB_SB_W + ix - KB_SB_X] = cp * ca / 32;
        }
    }
}

static void draw_kb(int dx, int alpha)
{
    int cx = KB_CX + dx;
    unsigned pas = mix(C_BG, C_PASSIVE, alpha);
    unsigned spec = mix(C_BG, mix(C_BG, C_PASSIVE, 128), alpha);
    unsigned sel = mix(C_BG, C_SEL, alpha), fg = mix(C_BG, C_FG, alpha);
    unsigned onsel = mix(C_BG, C_ONSEL, alpha);
    text(10 + dx, SB_H + 4, kb.title, F_CAP, mix(C_BG, C_MUTED, alpha));

    /* the still part of the ring from its tables; the lit key over it */
    uint32_t sp = spread(pas), sps = spread(spec);
    int ox = cx - KB_RO - 1, oy = KB_CY - KB_RO - 1;
    int rx0 = MAX(ox, 0), rx1 = MIN(cx + KB_RO, LCD_WIDTH - 1);
    for (int iy = 0; iy < KB_BOX; iy++)
    {
        fb_data *row = fb + (oy + iy) * fb_stride;
        const unsigned char *cv = kb_cov + iy * KB_BOX - ox;
        for (int x = rx0; x <= rx1; x++)
            if (cv[x])
                put_px(row + x, sp, cv[x]);
        if (iy >= KB_SB_H)
            continue;
        const unsigned char *cw = kb_cov_sp + iy * KB_SB_W - ox - KB_SB_X;
        int sx0 = MAX(ox + KB_SB_X, 0);
        int sx1 = MIN(ox + KB_SB_X + KB_SB_W - 1, LCD_WIDTH - 1);
        for (int x = sx0; x <= sx1; x++)
            if (cw[x])
                put_px(row + x, sps, cw[x]);
    }
    int m = kb_mid(kb.hl), h = kb_half(kb.hl);
    struct kb_arc lit = { (m - h + 3600) % 3600, (m + h) % 3600,
                          KB_RO - 1, KB_RI + 1, sel };
    kb_arcs(cx, KB_CY, &lit, 1);

    bool chars = kb.hl != KB_TOGGLE && kb.hl != KB_SPACE && kb.hl != KB_DEL;
    for (int k = 0; k < KB_N; k++)
    {
        int deg = kb_mid(k) / 10;
        int x = cx + (int)(KB_RM * fp14_sin(deg) >> 14);
        int y = KB_CY - (int)(KB_RM * fp14_cos(deg) >> 14);
        bool on = k == kb.hl;
        if (k == KB_TOGGLE)
        {
            /* small, an icon more than a word: the selected font at half */
            const char *s = kb_next_ring[kb.ring];
            int w = text_w(s, F_HOME) / 2;
            text_scaled(s, F_HOME, (x - w / 2) << 8, (y - font_h[F_HOME] / 4) << 8,
                        128, 128, on ? C_ONSEL : C_SEL, alpha);
        }
        else if (k == KB_SPACE)
            kb_mask(x, y + 1, ART_KB_SPACE_W, ART_KB_SPACE_H, art_kb_space,
                    on ? C_ONSEL : C_SEL, alpha);
        else if (k == KB_DEL)
            kb_mask(x, y, ART_KB_DELETE_W, ART_KB_DELETE_H, art_kb_delete,
                    on ? C_ONSEL : C_SEL, alpha);
        else
        {
            /* the lit key and its neighbours larger */
            int d = chars ? (k > kb.hl ? k - kb.hl : kb.hl - k) : 2;
            char buf[2];
            kb_glyph(x, y, kb_key_text(k, buf), d == 0 ? F_HOME : d == 1 ? F_LISTB : F_CAP,
                     on ? onsel : fg);
        }
    }

    /* the marks, each where its button is; the one held fills its ring */
    static const struct { int x, y; long b; } mk[4] = {
        { 0, -KB_MARK_D, BUTTON_MENU }, { 0, KB_MARK_D, BUTTON_PLAY },
        { -71, 0, BUTTON_LEFT }, { 71, 0, BUTTON_RIGHT },
    };
    static const unsigned char *const art[4] = {
        art_kb_cancel, art_kb_done, art_kb_left, art_kb_right,
    };
    static const unsigned char aw[4] = {
        ART_KB_CANCEL_W, ART_KB_DONE_W, ART_KB_LEFT_W, ART_KB_RIGHT_W,
    };
    static const unsigned char ah[4] = {
        ART_KB_CANCEL_H, ART_KB_DONE_H, ART_KB_LEFT_H, ART_KB_RIGHT_H,
    };
    unsigned dim = mix(C_BG, C_MUTED, 160);
    for (int i = 0; i < 4; i++)
    {
        int x = cx + mk[i].x, y = KB_CY + mk[i].y;
        bool held = kb.down == mk[i].b && !kb.fired;
        int vis = alpha;
        if (mk[i].b == BUTTON_PLAY && !kb_has_text())
            vis = alpha * 3 / 8;
        if (held)
        {
            int p = (int)MIN((NOW_US() - kb.down_t) / 1000 * 3600 / T_KB_HOLD, 3599ul);
            struct kb_arc a[2] = {
                { 0, 0, 11, 9, pas },
                { 0, MAX(p, 1), 11, 9, sel },
            };
            kb_arcs(x, y, a, 2);
        }
        kb_mask(x, y, aw[i], ah[i], art[i], held ? C_SEL : dim, vis);
    }

    /* the text, scrolled to keep the cursor in its room */
    int fh = font_h[F_HEAD], ty = KB_CY - fh / 2;
    int tw = text_w(kb.s, F_HEAD);
    char pre[KB_MAX + 1];
    strlcpy(pre, kb.s, (size_t)kb.cur + 1);
    int cw = text_w(pre, F_HEAD);
    int x0 = cx - KB_TEXT_W / 2, tx;
    if (tw <= KB_TEXT_W)
        tx = cx - tw / 2;
    else
        tx = x0 - clampi(cw - KB_TEXT_W / 2, 0, tw - KB_TEXT_W);
    if (kb.presel)
        fill(MAX(tx - 3, x0 - 3), ty, MIN(tw, KB_TEXT_W) + 6, fh, pas);
    use_clip(x0 - 3, ty, KB_TEXT_W + 6, fh);
    text(tx - (x0 - 3), 0, kb.s, F_HEAD, fg);
    if (!kb.presel)
        fill(tx + cw - (x0 - 3), 1, 2, fh - 2, sel);
    use_full();
}

static bool kb_word_start(void)
{
    return kb.cur == 0 || kb.s[kb.cur - 1] == ' ';
}

static void kb_clear(void)
{
    kb.s[0] = '\0';
    kb.len = kb.cur = 0;
    kb.presel = false;
}

static void kb_type(int k)
{
    if (k == KB_TOGGLE)
        kb.ring = (kb.ring + 1) % KR_N;
    else if (k == KB_DEL)
    {
        if (kb.presel)
            kb_clear();
        else if (kb.cur > 0)
        {
            int p = kb.cur - 1;
            while (p > 0 && ((unsigned char)kb.s[p] & 0xc0) == 0x80)
                p--;
            memmove(kb.s + p, kb.s + kb.cur, kb.len - kb.cur + 1);
            kb.len -= kb.cur - p;
            kb.cur = p;
        }
        if (kb.ring == KR_LOWER && kb_word_start())
            kb.ring = KR_UPPER;
    }
    else
    {
        char buf[2];
        const char *t = k == KB_SPACE ? " " : kb_key_text(k, buf);
        int n = strlen(t);
        if (kb.presel)
            kb_clear();
        if (kb.len + n > KB_MAX)
            return;
        memmove(kb.s + kb.cur + n, kb.s + kb.cur, kb.len - kb.cur + 1);
        memcpy(kb.s + kb.cur, t, n);
        kb.len += n;
        kb.cur += n;
        /* a word starts in capitals and goes on in small letters */
        if (k == KB_SPACE && kb.ring == KR_LOWER)
            kb.ring = KR_UPPER;
        else if (k != KB_SPACE && kb.ring == KR_UPPER)
            kb.ring = KR_LOWER;
    }
    tick();
    kb.typed = true;
#ifdef HAVE_WHEEL_POSITION
    /* typed with the thumb off the wheel: the next ring is one SELECT away */
    if (!kb.touched)
        kb.hl = KB_TOGGLE;
#endif
}

static void kb_move(int dir)
{
    int c = kb.cur;
    kb.presel = false;
    if (dir < 0 && c > 0)
        while (--c > 0 && ((unsigned char)kb.s[c] & 0xc0) == 0x80)
            ;
    else if (dir > 0 && c < kb.len)
        while (++c < kb.len && ((unsigned char)kb.s[c] & 0xc0) == 0x80)
            ;
    if (c != kb.cur)
        tick();
    kb.cur = c;
}

static void kb_close(void)
{
    kb.swallow = kb.down;   /* its release is not the list's */
    kb.down = 0;
    scene_capture();
    ui.view = V_NONE;
    go(TK_VIEW_CLOSE, "keyboard close");
}

/* the keyboard over the screen, text in it, selected when there is any
   (typing replaces it); done gets what was typed, and keeps the
   keyboard up returning false */
void kb_open(const char *title, const char *text,
                    bool (*done)(const char *s))
{
    memset(&kb, 0, sizeof(kb));
    strlcpy(kb.s, text, sizeof(kb.s));
    /* cut too long: on a character, not inside one */
    int n = strlen(kb.s), p = n;
    while (p > 0 && ((unsigned char)kb.s[p - 1] & 0xc0) == 0x80)
        p--;
    if (p > 0 && ((unsigned char)kb.s[p - 1] & 0x80))
    {
        unsigned char lead = kb.s[p - 1];
        if (n - (p - 1) < (lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : 2))
            kb.s[p - 1] = '\0';
    }
    kb.len = kb.cur = strlen(kb.s);
    kb.presel = kb.len != 0;
    kb.ring = kb.presel || kb_word_start() ? KR_UPPER : KR_LOWER;
    kb.hl = KB_TOGGLE;
    kb.title = title;
    kb.done = done;
    scene_capture();
    ui.view = V_KB;
    go(TK_VIEW_OPEN, "keyboard open");
}

static bool kb_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rel = b & BUTTON_REL, rep = b & BUTTON_REPEAT;
    switch (base)
    {
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
#ifndef HAVE_WHEEL_POSITION
            /* no thumb to follow: the turn walks round the ring */
            if (!rel && !kb.down)
            {
                kb.hl = (kb.hl + (base == BUTTON_SCROLL_FWD ? 1 : KB_N - 1)) % KB_N;
                tick();
            }
#endif
            break;
        case BUTTON_SELECT:
            if (!rel && !rep)
                kb_type(kb.hl);
            break;
        case BUTTON_MENU:
        case BUTTON_PLAY:
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            /* the key lit as the button went down is the one typed when it
               comes up: pressing the wheel moves the thumb on it */
            if (!rel && !rep && !kb.down)
            {
                kb.down = base;
                kb.down_key = kb.hl;
                kb.down_t = NOW_US();
                kb.fired = false;
            }
            else if (rel && base == kb.down)
            {
                if (!kb.fired)
                    kb_type(kb.down_key);
                kb.down = 0;
            }
            break;
    }
    return true;
}

/* a button held long enough acts, PREV / NEXT again while held; true
   while one is down */
static bool kb_step(void)
{
    if (ui.view != V_KB || !kb.down)
        return false;
    unsigned long now = NOW_US();
    int dir = kb.down == BUTTON_LEFT ? -1 : kb.down == BUTTON_RIGHT ? 1 : 0;
    if (!kb.fired && now - kb.down_t >= T_KB_HOLD * 1000ul)
    {
        kb.fired = true;
        kb.step_t = now;
        if (kb.down == BUTTON_MENU)
            kb_close();
        else if (kb.down == BUTTON_PLAY)
        {
            if (kb_has_text() && kb.done(kb.s))
                kb_close();
        }
        else
            kb_move(dir);
    }
    else if (kb.fired && dir && now - kb.step_t >= T_KB_STEP * 1000ul)
    {
        kb.step_t = now;
        kb_move(dir);
    }
    return true;
}

#ifdef HAVE_WHEEL_POSITION
/* the key under the thumb, kept until it is a step past its edge; a key
   lit just before the thumb lifted was slid onto, the one before stays.
   true when the lit key changed */
static bool kb_wheel(void)
{
    if (ui.view != V_KB)
        return false;
    int p = wheel_status(), was = kb.hl;
    unsigned long now = NOW_US();
    if (p >= 0)
    {
        int a = (2 * p + 1) * 1800 / 96;    /* the step's middle */
        if (kb.down)
            ;                               /* typed as it went down */
        else if (!kb.touched || kb_adist(a, kb_mid(kb.hl)) > kb_half(kb.hl) + 40)
        {
            int k = kb_key_at(a);
            if (k != kb.hl)
            {
                kb.hl_prev = kb.hl;
                kb.hl = k;
                kb.hl_t = now;
            }
        }
        kb.touched = true;
    }
    else if (kb.touched)
    {
        kb.touched = false;
        if (kb.typed)
            kb.hl = KB_TOGGLE;
        else if (now - kb.hl_t < T_KB_LIFT * 1000ul)
            kb.hl = kb.hl_prev;
        kb.typed = false;
    }
    return kb.hl != was;
}
#endif

/* the rest of the hold that closed the keyboard, whatever else comes
   between; a new press is not. True: the event is the keyboard's, and
   the caller drops it */
bool kb_swallow(long base, bool rel, bool rep)
{
    if (kb.swallow && base == kb.swallow)
    {
        if (rel || rep)
        {
            if (rel)
                kb.swallow = 0;
            return true;
        }
        kb.swallow = 0;
    }
    return false;
}

/* the keyboard's pass: the key under the thumb, then a held button. A
   held one fills its mark frame after frame; the thumb on the wheel is
   followed closely */
static unsigned kb_pass(void)
{
    unsigned f = 0;
#ifdef HAVE_WHEEL_POSITION
    if (kb_wheel())
        f |= VS_DIRTY;
#endif
    if (kb_step())
        f |= VS_ANIM;
    if (ui.view == V_KB && kb.touched)
        f |= VS_CLOSE;
    return f;
}

const struct view kb_view = {
    .handle = kb_handle,
    .draw = draw_kb,
    .step = kb_pass,
    .over = VO_NP | VO_QS,
};
