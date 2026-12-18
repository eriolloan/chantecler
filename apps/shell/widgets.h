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

/* The interface's drawing kit, shared by its screens: the theme's colours
   and metrics, its fonts, the framebuffer it draws straight into, and the
   primitives on top of them. Alphas run 0..256 unless said otherwise. */

#ifndef _SHELL_WIDGETS_H_
#define _SHELL_WIDGETS_H_

#include "plugin.h"

/* ---------- timer ---------- */
#if CONFIG_CPU == S5L8702 || CONFIG_CPU == S5L8720
#define NOW_US()    (*(volatile unsigned long *)0x3C7000B4)   /* TECNT, 1 us */
#else
#define NOW_US()    ((unsigned long)*rb->current_tick * (1000000ul / HZ))
#endif

/* ---------- themes: Plat in an accent, Affiche and Ludique in a
   colorway; each light or dark ---------- */
enum { TH_PLAT, TH_AFFICHE, TH_LUDIQUE };
/* the colours by role, set by pal_apply from the settings */
struct pal {
    bool dark;
    unsigned bg, fg, muted, surface, accent, onsel, sep, passive, track;
    unsigned line;          /* the full screens' drawings: the accent where it reads */
    /* toasts: the other way round from the screen, their icons in the
       kinds' colours; done is the accent as the other variant has it */
    unsigned toast, toast_fg, toast_dim, toast_track;
    unsigned toast_done, toast_tick, toast_info, toast_warn, toast_error;
};
extern struct pal pal;
#define C_BG        (pal.bg)
#define C_FG        (pal.fg)
#define C_MUTED     (pal.muted)
#define C_SURFACE   (pal.surface)
#define C_ACCENT    (pal.accent)
#define C_ONSEL     (pal.onsel)
#define C_LINE      (pal.line)
#define C_SEP       (pal.sep)
#define C_SEL       (pal.accent)
#define C_PASSIVE   (pal.passive)
#define C_TRACK     (pal.track)
#define C_TOAST     (pal.toast)
#define C_TOAST_FG  (pal.toast_fg)
#define C_TOAST_DIM (pal.toast_dim)
#define C_TOAST_TRACK (pal.toast_track)
#define C_TOAST_DONE  (pal.toast_done)
#define C_TOAST_TICK  (pal.toast_tick)
#define C_TOAST_INFO  (pal.toast_info)
#define C_TOAST_WARN  (pal.toast_warn)
#define C_TOAST_ERROR (pal.toast_error)
#define C_EMPTY     LCD_RGBPACK(0xe5, 0x48, 0x4d)    /* the battery's last sliver */

/* what a theme sets besides its colours and fonts */
struct metrics {
    short row_h, row_sel_h;     /* size.list.row, row-selected */
    short row2_h, row2_sel_h;   /* two-line rows: label + muted detail */
    short lead_cut;             /* lines of a block sit tighter than the
                                   fonts' height: their line gap's share */
    short hdr_y;                /* context line, under the title */
    bool caps;                  /* captions in capitals */
    short radius;               /* the selection's, the toast's, the cover's */
    short prog_h;               /* Now Playing's progress bar */
};
extern const struct metrics *met;

/* ---------- fonts ---------- */
enum { F_TITLE, F_HEAD, F_LIST, F_LISTB, F_SUB, F_CAP, F_HOME, F_ROW2, F_COUNT };
extern const char *const big_font_files[3];  /* the full screens' titles */
extern int fonts[F_COUNT];
extern int font_h[F_COUNT];
extern int font_theme;          /* whose fonts are loaded */
extern int font_gen;            /* rows' measures are of this load's */
extern bool fonts_missing;
/* the theme's fonts, those of another one let go; sets met */
void load_fonts(void);

/* ---------- screen ---------- */
extern struct viewport vp_full, vp_clip;
extern fb_data *fb;
extern int fb_stride;
/* text drawn in the current frame: the longest single call, and all of it */
extern unsigned long text_max_us, text_sum_us;
/* the clip in screen coordinates, for what is drawn straight into the
   framebuffer, and the viewport's origin on the screen */
extern int bl_x0, bl_y0, bl_x1, bl_y1;
extern int clip_x, clip_y;

/* ---------- small helpers ---------- */
static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline int lerp(int a, int b, int p) { return a + (b - a) * p / 256; }   /* p 0..256 */
static inline int ease(int t) /* ease-out cubic, 0..256 -> 0..256 */
{
    int u = 256 - clampi(t, 0, 256);
    return 256 - u * u / 256 * u / 256;
}

static inline unsigned mix(unsigned a, unsigned b, int t) /* a -> b, t 0..256 */
{
    int ar = RGB_UNPACK_RED(a), ag = RGB_UNPACK_GREEN(a), ab = RGB_UNPACK_BLUE(a);
    int br = RGB_UNPACK_RED(b), bg = RGB_UNPACK_GREEN(b), bb = RGB_UNPACK_BLUE(b);
    return LCD_RGBPACK(lerp(ar, br, t), lerp(ag, bg, t), lerp(ab, bb, t));
}



/* 565 spread to 0x07E0F81F: 5 guard bits per field, alpha 0..32 */
#define M_GRB   0x07E0F81Ful
#define M_LO    0x07E0F81Ful
#define M_HI    0x07C0F83Ful
static inline uint32_t spread(unsigned c) { return (c | (c << 16)) & M_GRB; }

static inline void put_px(fb_data *d, uint32_t sp, unsigned a)     /* a 0..32 */
{
    if (a < 32)
    {
        uint32_t o = spread(*d);
        sp = ((o * (32 - a) + sp * a) >> 5) & M_GRB;
    }
    *d = (fb_data)(sp | (sp >> 16));
}

/* blend into a framebuffer pixel; c spread, a 0..32 */
static inline void blend_at(int x, int y, uint32_t c, uint32_t a)
{
    if ((unsigned)x >= LCD_WIDTH || (unsigned)y >= LCD_HEIGHT)
        return;
    fb_data *d = fb + y * fb_stride + x;
    uint32_t b = spread(*d);
    uint32_t o = ((((c - b) * a) >> 5) + b) & M_GRB;
    *d = (fb_data)(o | (o >> 16));
}

/* the share of a pixel inside an edge it is e (1/64 px) within, 0..64 */
static inline int cov64(int e) { return clampi(e + 32, 0, 64); }

/* the variant the settings ask for, auto's by the clock: true when the
   colours changed */
bool pal_apply(void);

/* ---------- drawing ---------- */
void fill(int x, int y, int w, int h, unsigned c);
int text_w(const char *s, int f);
void text(int x, int y, const char *s, int f, unsigned c);
void text_right(int xr, int y, const char *s, int f, unsigned c);
/* a row's cached measure, of the fonts loaded now */
#define FIT_KEY(k) ((k) + (font_gen & 31) * 1024)
/* the longest prefix of s that fits maxw, "..." appended when cut;
   returns the prefix length (-1: the whole string fits) */
int fit_len(const char *s, int f, int maxw);
const char *fitted(const char *s, int len);
void use_full(void);
/* clip to a rectangle: drawing coordinates become relative to it */
void use_clip(int x, int y, int w, int h);
/* darken rows [y0, y1) towards black, k 0..32 = kept fraction / 32 */
void darken(int y0, int y1, unsigned k);
/* background -> transparent band: row y0 is fully bg, y0+h untouched */
void fade_band(int x0, int x1, int y0, int h);
void blit(const fb_data *src, int sstride, int x, int y, int w, int h, int alpha);
/* fill() at an opacity */
void fill_a(int x, int y, int w, int h, unsigned c, int alpha);
/* s in font f, its top left at (x8, y8) in 1/256 px, kx / 256 and ky / 256
   screen pixels per font pixel across and down, in ink c */
void text_scaled(const char *s, int f, int x8, int y8, int kx, int ky,
                 unsigned c, int alpha);
/* s on its way from font fa (q 0) to font fb (q 256); xf 0..256 is how
   much of fb shows */
void text_morph(const char *s, int fa, int fb, int x8, int y8, int q, int xf,
                unsigned c, int alpha);
#define CORNER_MAX 16
/* fill_a() with its corners rounded r px */
void fill_r(int x, int y, int w, int h, int r, unsigned c, int alpha);
/* what is drawn in the rectangle, its corners rounded r px against bg */
void round_out(int x, int y, int w, int h, int r, unsigned bg);
void draw_slider(int x, int y, int w, int frac, bool on, bool ed, int al);
void draw_switch(int x, int y, bool val, bool on, int al);
#define STAR_W      11
#define STAR_STEP   14
/* a star, its left half lit up to lit_w px */
void draw_star(int x, int y, int lit_w, unsigned on, unsigned off);
/* five stars for a rating 0..10, a half star a step */
void draw_stars(int x, int y, int v, unsigned on, unsigned off);
/* a coverage mask painted in c, vis 0..256 */
void paint_mask(int x, int y, int w, int h, const unsigned char *m,
                unsigned c, int vis);
/* c over a rectangle at vis 0..256 */
void veil(int x, int y, int w, int h, unsigned c, int vis);
/* what is drawn between the two shows at alpha over what was under rows
   y..y+h; group_begin returns the alpha to draw with (256 while grouped) */
int group_begin(int y, int h, int alpha);
void group_end(void);
int isqrt(unsigned v);
/* a segment with round ends, anti-aliased; ends and half width in 1/64 px */
void capsule(int ax, int ay, int bx, int by, int hw, unsigned c, int alpha);

/* ---------- selector: a box sliding between n equal choices ---------- */
#define SEG_H 30
/* the bar from x, w wide; the box at at/256 choices from the left, choice
   sel labelled as chosen; act 0..256 how much the row has the wheel,
   alpha the whole */
void w_seg(int x, int y, int w, const char *const *lab, int n, int at, int sel,
           int act, int alpha);

/* ---------- tweens: ease-out from where it is to where it goes ---------- */
struct tween { int from, to; unsigned long t0; short dur; };
int tw_at(const struct tween *t, unsigned long now);
void tw_go(struct tween *t, int to, unsigned long now, int dur);
void tw_set(struct tween *t, int v);
bool tw_moving(const struct tween *t, unsigned long now);

/* ---------- envelopes: in (ease-out), held, out (linear), from t0 ---------- */
struct envelope { unsigned long t0; short in, hold, out; };
/* how far in it came and how visible it is, 0..256 each: false once gone */
bool env_at(const struct envelope *e, unsigned long now, int *in, int *vis);
/* coming in or fading out: frames to draw */
bool env_moving(const struct envelope *e, unsigned long now);
/* ms until it starts fading out */
long env_due(const struct envelope *e, unsigned long now);

#endif /* _SHELL_WIDGETS_H_ */
