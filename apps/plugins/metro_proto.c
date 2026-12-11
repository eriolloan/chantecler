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

/* Prototype of the sliding ("Metro") UI engine, run as a plugin so it can be
   measured on the device before any of it moves into the core.

   - Library columns from the real database: Artist / Album / Genre, then
     albums, then tracks. Columns slide between fixed slots, the title
     slides at its own pace, the selection sits on a fixed focus line and
     opens its row's margins.
   - A settings panel (demo values) with a switch, a slider that captures
     the wheel, a choice row and headers.
   - The Now Playing panel, opened by a long press on MENU, staggered in.

   Every frame is drawn in full straight into the framebuffer: lcd_update()
   copies it out to the DMA buffer, so the next frame can be drawn while the
   LCD is still being fed. Frame times are logged per animation to
   ROCKBOX_DIR/metro_proto.txt; a long press on PLAY toggles an fps overlay.

   Colours, sizes and positions are the "Plat" theme of the Penpot mock-ups;
   the fonts are Red Hat Display converted with tools/convttf. */

#include "plugin.h"

/* ---------- timer ---------- */
#if CONFIG_CPU == S5L8702 || CONFIG_CPU == S5L8720
#define NOW_US()    (*(volatile unsigned long *)0x3C7000B4)   /* TECNT, 1 us */
#else
#define NOW_US()    ((unsigned long)*rb->current_tick * (1000000ul / HZ))
#endif

/* ---------- theme: Plat ---------- */
#define C_BG        LCD_RGBPACK(0xff, 0xff, 0xff)
#define C_FG        LCD_RGBPACK(0x00, 0x00, 0x00)
#define C_MUTED     LCD_RGBPACK(0x5c, 0x5c, 0x5c)
#define C_SURFACE   LCD_RGBPACK(0xf2, 0xf2, 0xf2)
#define C_ACCENT    LCD_RGBPACK(0x04, 0x4c, 0xc7)
#define C_ONSEL     LCD_RGBPACK(0xff, 0xff, 0xff)
#define C_SEP       LCD_RGBPACK(0x8c, 0x8c, 0x8c)
#define C_SEL       LCD_RGBPACK(0x04, 0x4c, 0xc7)
#define C_PASSIVE   LCD_RGBPACK(0xb9, 0xc4, 0xf2)

#define ROW_H       26      /* size.list.row */
#define ROW_SEL_H   30      /* size.list.row-selected */
#define ROW_EDIT_H  38      /* size.list.row-editing */
#define HEADER_H    22      /* size.list.header */
#define TEXT_INSET  2       /* space.list.text-inset */
#define FOCUS_Y     120     /* layout.focus.y */
#define LIST_TOP    96      /* layout.list.top */
#define HOME_X      24      /* layout.home.x */
#define PASSIVE_X   (-8)    /* layout.passive.x */
#define ACTIVE_X    148     /* layout.active.x */
#define COL_STEP    156     /* layout.column.step */
#define COL_W       148     /* layout.column.width */
#define ROOT_W      136
#define WPASSIVE_X  (-104)  /* layout.passive.wide.x */
#define WACTIVE_X   40      /* layout.active.wide.x */
#define WCOL_W      264     /* layout.column.wide.width */
#define TITLE_STEP  48      /* layout.title.step */
#define ART2_X      184     /* layout.art.l2.x */
#define ART2_Y      (-40)   /* layout.art.l2.y */
#define SPLIT_X     160     /* layout.pane.split */
#define SB_H        16      /* statusbar.height */

#define T_LEVEL     210     /* ms, enter / leave a level */
#define T_NP_OPEN   250
#define T_NP_CLOSE  200
#define T_EDIT      150
#define SCROLL_TAU  60      /* ms, time constant of the list chasing its target */

/* ---------- fonts ---------- */
enum { F_TITLE, F_HEAD, F_LIST, F_SUB, F_CAP, F_COUNT };
static const char *const font_files[F_COUNT] = {
    FONT_DIR "/34-RedHatDisplay-Black.fnt",
    FONT_DIR "/20-RedHatDisplay-Bold.fnt",
    FONT_DIR "/16-RedHatDisplay-SemiBold.fnt",
    FONT_DIR "/14-RedHatDisplay-SemiBold.fnt",
    FONT_DIR "/12-RedHatDisplay-SemiBold.fnt",
};
static int fonts[F_COUNT];
static int font_h[F_COUNT];
static bool fonts_missing;

/* ---------- screen ---------- */
static struct viewport vp_full, vp_clip;
static fb_data *fb;
static int fb_stride;

/* ---------- small helpers ---------- */
static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static int lerp(int a, int b, int p) { return a + (b - a) * p / 256; }   /* p 0..256 */
static int ease(int t) /* ease-out cubic, 0..256 -> 0..256 */
{
    int u = 256 - clampi(t, 0, 256);
    return 256 - u * u / 256 * u / 256;
}

static unsigned mix(unsigned a, unsigned b, int t) /* a -> b, t 0..256 */
{
    int ar = RGB_UNPACK_RED(a), ag = RGB_UNPACK_GREEN(a), ab = RGB_UNPACK_BLUE(a);
    int br = RGB_UNPACK_RED(b), bg = RGB_UNPACK_GREEN(b), bb = RGB_UNPACK_BLUE(b);
    return LCD_RGBPACK(lerp(ar, br, t), lerp(ag, bg, t), lerp(ab, bb, t));
}

static void fill(int x, int y, int w, int h, unsigned c)
{
    if (w <= 0 || h <= 0)
        return;
    rb->lcd_set_foreground(c);
    rb->lcd_fillrect(x, y, w, h);
}

static int text_w(const char *s, int f)
{
    int w, h;
    rb->font_getstringsize((const unsigned char *)s, &w, &h, fonts[f]);
    return w;
}

static void text(int x, int y, const char *s, int f, unsigned c)
{
    rb->lcd_setfont(fonts[f]);
    rb->lcd_set_foreground(c);
    rb->lcd_putsxy(x, y, (const unsigned char *)s);
}

static void text_right(int xr, int y, const char *s, int f, unsigned c)
{
    text(xr - text_w(s, f), y, s, f, c);
}

/* the whole screen, or a clip rectangle; coordinates stay screen-absolute
   inside the clip because drawing goes through vp_full offsets */
static void use_full(void)
{
    rb->lcd_set_viewport(&vp_full);
    rb->lcd_set_drawmode(DRMODE_FG);
}

/* clip to a rectangle: drawing coordinates become relative to it */
static int clip_x, clip_y;
static void use_clip(int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    vp_clip.x = x; vp_clip.y = y;
    vp_clip.width = clampi(w, 1, LCD_WIDTH - x);
    vp_clip.height = clampi(h, 1, LCD_HEIGHT - y);
    clip_x = x; clip_y = y;
    rb->lcd_set_viewport(&vp_clip);
    rb->lcd_set_drawmode(DRMODE_FG);
}

/* darken rows [y0, y1) towards black, k 0..32 = kept fraction / 32 */
#define M_LO    0x07E0F81Ful
#define M_HI    0x07C0F83Ful
static void darken(int y0, int y1, unsigned k)
{
    y0 = clampi(y0, 0, LCD_HEIGHT);
    y1 = clampi(y1, 0, LCD_HEIGHT);
    for (int y = y0; y < y1; y++)
    {
        uint32_t *d = (uint32_t *)(void *)(fb + y * fb_stride);
        for (int x = 0; x < LCD_WIDTH / 2; x++)
        {
            uint32_t w = d[x];
            uint32_t lo = ((w & M_LO) * k >> 5) & M_LO;
            uint32_t hi = (((w >> 5) & M_HI) * k >> 5) & M_HI;
            d[x] = lo | (hi << 5);
        }
    }
}

/* ---------- frame statistics ---------- */
#define MAX_SESSIONS 80
struct session {
    char what[16];
    int frames;
    unsigned long span_us, max_gap_us, draw_us, max_draw_us;
};
static struct session sessions[MAX_SESSIONS];
static int nsessions;
static struct session *cur_sess;
static unsigned long last_frame_us;
static const char *pending_what = "idle";
static bool show_fps;
static unsigned long ov_gap_us, ov_draw_us;

static void session_mark(const char *what) { pending_what = what; }

static void session_frame(unsigned long start_us, unsigned long draw_us)
{
    if (!cur_sess)
    {
        if (nsessions >= MAX_SESSIONS)
        {
            rb->memmove(sessions, sessions + 1, sizeof(sessions[0]) * (MAX_SESSIONS - 1));
            nsessions--;
        }
        cur_sess = &sessions[nsessions++];
        rb->memset(cur_sess, 0, sizeof(*cur_sess));
        rb->strlcpy(cur_sess->what, pending_what, sizeof(cur_sess->what));
    }
    else
    {
        unsigned long gap = start_us - last_frame_us;
        cur_sess->span_us += gap;
        if (gap > cur_sess->max_gap_us)
            cur_sess->max_gap_us = gap;
        ov_gap_us = gap;
    }
    cur_sess->frames++;
    cur_sess->draw_us += draw_us;
    if (draw_us > cur_sess->max_draw_us)
        cur_sess->max_draw_us = draw_us;
    ov_draw_us = draw_us;
    last_frame_us = start_us;
}

static void session_end(void)
{
    if (cur_sess && cur_sess->frames < 2)
        nsessions--;        /* a single redraw is not an animation */
    cur_sess = NULL;
}

static void write_log(void)
{
    int fd = rb->open(ROCKBOX_DIR "/metro_proto.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    rb->fdprintf(fd, "metro_proto frame log (%s)\n", fonts_missing ?
                 "FONTS MISSING, UI font used" : "Red Hat Display");
    rb->fdprintf(fd, "what           frames  span_ms  fps   max_gap_ms  draw_avg_ms  draw_max_ms\n");
    for (int i = 0; i < nsessions; i++)
    {
        struct session *s = &sessions[i];
        int gaps = s->frames - 1;
        unsigned long fps10 = s->span_us ? (unsigned long)(10000000ull * gaps / s->span_us) : 0;
        unsigned long avg = s->draw_us / s->frames;
        rb->fdprintf(fd, "%-14s %6d %8lu %3lu.%lu %8lu.%lu %9lu.%lu %10lu.%lu\n",
                     s->what, s->frames, s->span_us / 1000, fps10 / 10, fps10 % 10,
                     s->max_gap_us / 1000, s->max_gap_us / 100 % 10,
                     avg / 1000, avg / 100 % 10,
                     s->max_draw_us / 1000, s->max_draw_us / 100 % 10);
    }
    rb->close(fd);
}

/* ---------- data ---------- */
enum colkind { K_ROOT, K_ARTISTS, K_ALBUMS, K_GENRES, K_TRACKS, K_PANEL };

struct item {
    const char *name;
    const char *file;       /* tracks */
    int32_t seek;           /* tag file position, for filters */
    int sort;
};

struct arena { char *base; size_t size, items_used, str_used; };

struct column {
    enum colkind kind;
    struct item *items;
    int count;
    int sel;                /* target row */
    int pos;                /* animated row position, 1/256 */
    int filt_tag[2];
    int32_t filt_seek[2];
    int nfilt;
    struct arena *ar;
};

#define MAX_LEVELS 4
static struct column cols[MAX_LEVELS];
static struct arena arenas[MAX_LEVELS];
static char subtitles[MAX_LEVELS][48];
static int depth;           /* current level */

static struct item root_items[] = {
    { "Artist", NULL, 0, 0 }, { "Album", NULL, 0, 0 },
    { "Genre", NULL, 0, 0 },  { "Settings", NULL, 0, 0 },
};

/* settings panel (demo values) */
enum pkind { P_SLIDER, P_LINK, P_SWITCH, P_HEADER, P_CHOICE };
struct prow { enum pkind kind; const char *label; const char *value; int val, max; };
static const char *const crossfeed_vals[] = { "Off", "Meier", "Custom" };
static struct prow prows[] = {
    { P_SLIDER, "Idle Poweroff", NULL, 4, 12 },
    { P_LINK,   "Time & Date",   NULL, 0, 0 },
    { P_LINK,   "Language",      "English", 0, 0 },
    { P_HEADER, "LIBRARY",       NULL, 0, 0 },
    { P_SWITCH, "Auto Update",   NULL, 1, 1 },
    { P_CHOICE, "Crossfeed",     NULL, 0, 2 },
    { P_HEADER, "ABOUT",         NULL, 0, 0 },
    { P_LINK,   "Rockbox Info",  NULL, 0, 0 },
    { P_LINK,   "Running Time",  NULL, 0, 0 },
};
#define NPROWS ((int)ARRAYLEN(prows))
static struct item prow_items[NPROWS];
static bool editing;
static int edit_p;          /* 0..256, row opening while the slider has the wheel */
static unsigned long edit_t0;
static int edit_from;

static void *arena_items(struct arena *a, size_t n)
{
    size_t need = n * sizeof(struct item);
    if (a->items_used + need + a->str_used > a->size)
        return NULL;
    void *p = a->base + a->items_used;
    a->items_used += need;
    return p;
}

static const char *arena_str(struct arena *a, const char *s)
{
    size_t n = rb->strlen(s) + 1;
    if (a->items_used + a->str_used + n > a->size)
        return NULL;
    a->str_used += n;
    char *d = a->base + a->size - a->str_used;
    rb->memcpy(d, s, n);
    return d;
}

static int cmp_name(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    return rb->strcasecmp(x->name, y->name);
}

static int cmp_track(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    if (x->sort != y->sort)
        return x->sort - y->sort;
    return rb->strcasecmp(x->name, y->name);
}

static char tcs_buf[TAG_MAXLEN + 32];
static char fn_buf[MAX_PATH];
static uint32_t uniqbuf[8192];

/* items grow from the arena start, strings from its end */
static bool load_column(struct column *c)
{
    static const int tag_of[] = {
        [K_ARTISTS] = tag_artist, [K_ALBUMS] = tag_album,
        [K_GENRES] = tag_genre, [K_TRACKS] = tag_title,
    };
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;

    if (!rb->tagcache_search(&tcs, tag_of[c->kind]))
        return false;
    for (int i = 0; i < c->nfilt; i++)
        rb->tagcache_search_add_filter(&tcs, c->filt_tag[i], c->filt_seek[i]);
    if (c->nfilt)
        rb->tagcache_search_set_uniqbuf(&tcs, uniqbuf, sizeof(uniqbuf));

    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        it->name = arena_str(a, tcs.result);
        it->seek = tcs.result_seek;
        it->file = NULL;
        it->sort = 0;
        if (c->kind == K_TRACKS)
        {
            long disc = rb->tagcache_get_numeric(&tcs, tag_discnumber);
            long trk = rb->tagcache_get_numeric(&tcs, tag_tracknumber);
            it->sort = (disc > 0 ? disc : 0) * 1000 + (trk > 0 ? trk : 0);
            if (rb->tagcache_retrieve(&tcs, tcs.idx_id, tag_filename, fn_buf, sizeof(fn_buf)))
                it->file = arena_str(a, fn_buf);
        }
        if (!it->name || (c->kind == K_TRACKS && !it->file))
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        c->count++;
    }
    rb->tagcache_search_finish(&tcs);
    /* strings were appended from the top while items grew: items stay valid */
    rb->qsort(c->items, c->count, sizeof(struct item),
              c->kind == K_TRACKS ? cmp_track : cmp_name);
    return c->count > 0;
}

/* ---------- rows ---------- */
static bool row_is_header(const struct column *c, int k)
{
    return c->kind == K_PANEL && prows[k].kind == P_HEADER;
}

/* selection weight of row k for the animated position, 0..256 */
static int row_weight(const struct column *c, int k)
{
    int d = k * 256 - c->pos;
    if (d < 0) d = -d;
    return row_is_header(c, k) ? 0 : clampi(256 - d, 0, 256);
}

static int row_h(const struct column *c, int k)
{
    if (row_is_header(c, k))
        return HEADER_H;
    int w = row_weight(c, k);
    int h = ROW_H + (ROW_SEL_H - ROW_H) * w / 256;
    if (c->kind == K_PANEL && k == c->sel && prows[k].kind == P_SLIDER)
        h += (ROW_EDIT_H - ROW_SEL_H) * edit_p / 256 * w / 256;
    return h;
}

/* ---------- layout per level ---------- */
static bool panel_at(int d) { return d > 0 && cols[d].kind == K_PANEL; }

static void slot(int i, int d, int *x, int *w)
{
    *w = i == 0 ? ROOT_W : COL_W;
    if (d == 0)
    {
        *x = i == 0 ? HOME_X : LCD_WIDTH + 8;
        return;
    }
    if (panel_at(i) && i >= d)
        *w = WCOL_W;
    if (d == 3)
    {
        if (i == 3) { *x = 8; *w = SPLIT_X - 16; }
        else *x = PASSIVE_X - COL_STEP * (3 - i);
        return;
    }
    if (i == d)
        *x = panel_at(d) ? WACTIVE_X : ACTIVE_X;
    else if (i == d - 1)
        *x = panel_at(d) ? WPASSIVE_X : PASSIVE_X;
    else if (i < d)
        *x = PASSIVE_X - COL_STEP * (d - 1 - i);
    else
        *x = LCD_WIDTH + 8;
}

static void art_rect(int d, int *x, int *y, int *w, int *h)
{
    if (d < 2 || panel_at(1)) { *x = LCD_WIDTH; *y = ART2_Y; *w = LCD_WIDTH - ART2_X; *h = 140; }
    else if (d == 2) { *x = ART2_X; *y = ART2_Y; *w = LCD_WIDTH - ART2_X; *h = 140; }
    else { *x = SPLIT_X; *y = 0; *w = LCD_WIDTH - SPLIT_X; *h = LCD_HEIGHT; }
}

static int sb_width(int d)
{
    return d == 2 && !panel_at(1) ? ART2_X : d == 3 ? SPLIT_X : LCD_WIDTH;
}

/* ---------- animation state ---------- */
static int tr_from, tr_to;
static unsigned long tr_t0;
static bool tr_on;
static int tr_p = 256;      /* eased progress of the level change */

static bool np_open;        /* target */
static bool np_anim;
static unsigned long np_t0;
static int np_t = 0;        /* ms into the current open/close */
static bool np_quick;
static int np_chip;
static int chip_val[4];
static const char *const chip_label[4] = { "Shuffle", "Repeat", "Sleep", "Speed" };
static const char *const chip_vals[4][4] = {
    { "Off", "On", NULL, NULL }, { "Off", "One", "All", NULL },
    { "Off", "15 min", "30 min", "60 min" }, { "1.0x", "1.25x", "1.5x", "0.75x" },
};

/* ---------- drawing: lists ---------- */
static void draw_slider(int x, int y, int w, int frac, bool on, bool ed)
{
    int th = ed ? 6 : 4, h = ed ? 18 : 14;
    int ty = y + (h - th) / 2, fw = w * frac / 256, tw = ed ? 6 : 4;
    fill(x, ty, w, th, on ? mix(C_SEL, C_ONSEL, 90) : C_SURFACE);
    fill(x, ty, fw, th, on ? C_ONSEL : C_ACCENT);
    fill(x + MIN(fw, w - tw), y, tw, h, on ? C_ONSEL : C_FG);
}

static void draw_switch(int x, int y, bool val, bool on)
{
    unsigned ink = on ? C_ONSEL : C_FG;
    if (val)
    {
        fill(x, y, 28, 14, on ? C_ONSEL : C_ACCENT);
        fill(x + 16, y + 2, 10, 10, on ? C_SEL : C_BG);
    }
    else
    {
        rb->lcd_set_foreground(ink);
        rb->lcd_drawrect(x, y, 28, 14);
        fill(x + 2, y + 2, 10, 10, ink);
    }
}

/* one column; act = how active it is (0 passive .. 256 active) */
static void draw_column(int i, int x, int w, int top_abs, int act, int anchor)
{
    struct column *c = &cols[i];
    if (x >= LCD_WIDTH || x + w <= 0 || c->count == 0)
        return;
    use_clip(0, top_abs, LCD_WIDTH, LCD_HEIGHT - top_abs);
    int ox = x - clip_x;

    /* row tops around the animated position */
    int a = clampi(c->pos >> 8, 0, c->count - 1);
    int f = c->pos & 255;
    int ha = row_h(c, a);
    int hb = a + 1 < c->count ? row_h(c, a + 1) : ha;
    int top_a;
    {
        int centred = FOCUS_Y - ha / 2 - f * (ha + hb) / 2 / 256;
        int anchored = LIST_TOP + 9;     /* row 0 top for the root at rest */
        for (int k = 0; k < a; k++)
            anchored += row_h(c, k);
        top_a = lerp(anchored, centred, anchor);
    }
    top_a -= clip_y;

    /* sliding selection box */
    {
        int by = top_a + f * ha / 256;
        int bh = lerp(ha, hb, f);
        if (row_is_header(c, a)) { by = top_a + ha; bh = hb; }
        fill(ox, by, w, bh, mix(C_PASSIVE, C_SEL, act));
    }

    /* walk up to the first visible row */
    int k = a, y = top_a;
    while (k > 0 && y > -ROW_SEL_H)
    {
        k--;
        y -= row_h(c, k);
    }
    char buf[24];
    for (; k < c->count && y < LCD_HEIGHT - clip_y; y += row_h(c, k), k++)
    {
        int h = row_h(c, k);
        int wgt = row_weight(c, k) * act / 256;
        int fade = y < 0 ? 180 : 0;            /* rows cut by the top fade out */
        unsigned fg = mix(mix(C_FG, C_ONSEL, wgt), C_BG, fade);
        unsigned muted = mix(mix(C_MUTED, C_ONSEL, wgt), C_BG, fade);
        bool on = wgt > 128;

        if (c->kind == K_PANEL)
        {
            struct prow *p = &prows[k];
            if (p->kind == P_HEADER)
            {
                text(ox + TEXT_INSET, y + 8, p->label, F_CAP, mix(C_MUTED, C_BG, fade));
                continue;
            }
            rb->lcd_set_foreground(mix(C_SEP, C_BG, fade));
            rb->lcd_hline(ox, ox + w - 1, y);
            int ty = y + (h - font_h[F_LIST]) / 2;
            int xr = ox + w - 8;
            bool ed = k == c->sel && p->kind == P_SLIDER && edit_p > 0;
            if (ed && edit_p > 128)
            {
                text(ox + TEXT_INSET + 6, y + 3, p->label, F_CAP, fg);
                rb->snprintf(buf, sizeof(buf), "%d min", p->val * 5);
                text_right(xr, y + 15, buf, F_LIST, fg);
                draw_slider(ox + 8, y + 17, w - 72, p->val * 256 / p->max, on, true);
                continue;
            }
            text(ox + TEXT_INSET + 4, ty, p->label, F_LIST, fg);
            switch (p->kind)
            {
                case P_LINK:
                    text_right(xr, ty, ">", F_LIST, fg);
                    if (p->value)
                        text_right(xr - 16, ty, p->value, F_LIST, muted);
                    break;
                case P_CHOICE:
                    text_right(xr, ty, crossfeed_vals[p->val], F_LIST, fg);
                    break;
                case P_SWITCH:
                    draw_switch(xr - 28, y + (h - 14) / 2, p->val, on);
                    break;
                case P_SLIDER:
                    draw_slider(xr - 72, y + (h - 14) / 2, 72, p->val * 256 / p->max, on, false);
                    rb->snprintf(buf, sizeof(buf), "%d min", p->val * 5);
                    text_right(xr - 80, ty, buf, F_LIST, muted);
                    break;
                default:
                    break;
            }
            continue;
        }

        rb->lcd_set_foreground(mix(C_SEP, C_BG, fade));
        rb->lcd_hline(ox, ox + w - 1, y);
        text(ox + TEXT_INSET, y + (h - font_h[F_LIST]) / 2, c->items[k].name, F_LIST, fg);
    }
}

/* ---------- drawing: chrome ---------- */
static void draw_note(int x, int y, int w, int h, unsigned col)
{
    int cx = x + w / 2, cy = y + h / 2;
    fill(cx - 2, cy - 16, 4, 26, col);          /* stem */
    fill(cx - 2, cy - 16, 14, 7, col);          /* flag */
    fill(cx - 11, cy + 4, 11, 9, col);          /* head */
}

static void draw_statusbar(int w)
{
    char buf[12];
    struct tm *tm = rb->get_time();
    use_full();
    fill(0, 0, w, SB_H, C_BG);
    int st = rb->audio_status();
    if (st & AUDIO_STATUS_PLAY)
    {
        rb->lcd_set_foreground(C_FG);
        if (st & AUDIO_STATUS_PAUSE)
        {
            fill(8, 4, 2, 8, C_FG);
            fill(12, 4, 2, 8, C_FG);
        }
        else
            for (int i = 0; i < 4; i++)
                rb->lcd_vline(8 + i * 2, 4 + i, 11 - i), rb->lcd_vline(9 + i * 2, 4 + i, 11 - i);
    }
    /* battery, percentage, time: right-aligned to the bar's own width */
    int lvl = rb->battery_level();
    int bx = w - 28;
    rb->lcd_set_foreground(C_FG);
    rb->lcd_drawrect(bx, 3, 18, 10);
    fill(bx + 18, 6, 2, 4, C_FG);
    fill(bx + 2, 5, 14 * clampi(lvl, 0, 100) / 100, 6, C_FG);
    rb->snprintf(buf, sizeof(buf), "%d%%", clampi(lvl, 0, 100));
    text_right(bx - 4, 1, buf, F_CAP, C_FG);
    rb->snprintf(buf, sizeof(buf), "%02d:%02d", tm ? tm->tm_hour : 0, tm ? tm->tm_min : 0);
    text_right(bx - 4 - text_w("100%", F_CAP) - 6, 1, buf, F_CAP, C_FG);
}

/* ---------- drawing: Now Playing panel ---------- */
struct stage { int p, dy; };
static struct stage stage_at(int t, int delay)
{
    struct stage s;
    s.p = ease((t - delay) * 256 / 170);
    s.dy = 48 * (256 - s.p) / 256;
    return s;
}

static void wrap2(const char *s, int f, int w, char *l1, char *l2, size_t n)
{
    /* longest prefix ending at a space that fits, the rest on line 2 */
    rb->strlcpy(l1, s, n);
    l2[0] = '\0';
    if (text_w(l1, f) <= w)
        return;
    int cut = -1;
    for (int i = 0; l1[i]; i++)
    {
        if (l1[i] != ' ')
            continue;
        l1[i] = '\0';
        bool fits = text_w(l1, f) <= w;
        l1[i] = ' ';
        if (!fits)
            break;
        cut = i;
    }
    if (cut < 0)
        return;
    rb->strlcpy(l2, s + cut + 1, n);
    l1[cut] = '\0';
}

static void draw_np(int t, bool opening)
{
    int pp = opening ? ease(t * 256 / 170) : 256 - ease(t * 256 / T_NP_CLOSE);
    int py = SB_H + (LCD_HEIGHT - SB_H) * (256 - pp) / 256;
    struct stage s_art = { pp, 0 }, s_meta, s_prog, s_quick;
    if (opening)
    {
        s_meta = stage_at(t, 40);
        s_prog = stage_at(t, 60);
        s_quick = stage_at(t, 80);
    }
    else
        s_meta = s_prog = s_quick = s_art;      /* closing: no stagger */

    use_full();
    darken(SB_H, py, 32 - 16 * pp / 256);
    fill(0, py, LCD_WIDTH, LCD_HEIGHT - py, C_BG);

    struct mp3entry *id3 = (rb->audio_status() & AUDIO_STATUS_PLAY) ? rb->audio_current_track() : NULL;
    char l1[64], l2[64], buf[32];

    /* art */
    {
        unsigned a = s_art.p;
        int y = py + 8 + s_art.dy;
        fill(16, y, 112, 112, mix(C_BG, C_SURFACE, a));
        draw_note(16, y, 112, 112, mix(C_BG, C_MUTED, a));
    }
    /* metadata + volume */
    {
        unsigned a = s_meta.p;
        int y = py + 8 + s_meta.dy;
        const char *title = id3 && id3->title ? id3->title : id3 ? rb->strrchr(id3->path, '/') + 1 : "Nothing playing";
        wrap2(title, F_HEAD, 148, l1, l2, sizeof(l1));
        text(140, y, l1, F_HEAD, mix(C_BG, C_FG, a));
        y += font_h[F_HEAD];
        if (l2[0])
        {
            text(140, y, l2, F_HEAD, mix(C_BG, C_FG, a));
            y += font_h[F_HEAD];
        }
        y += 2;
        if (id3)
        {
            text(140, y, id3->artist ? id3->artist : "", F_SUB, mix(C_BG, C_FG, a));
            y += font_h[F_SUB] + 2;
            text(140, y, id3->album ? id3->album : "", F_SUB, mix(C_BG, C_MUTED, a));
            y += font_h[F_SUB] + 8;
            rb->snprintf(buf, sizeof(buf), "%d of %d", rb->playlist_get_display_index(), rb->playlist_amount());
            text(140, y, buf, F_CAP, mix(C_BG, C_MUTED, a));
        }
        int vmin = rb->sound_min(SOUND_VOLUME), vmax = rb->sound_max(SOUND_VOLUME);
        int vol = rb->global_status->volume;
        int pct = (vol - vmin) * 100 / (vmax - vmin);
        int vy = py + 8 + s_meta.dy;
        fill(304, vy, 4, 112, mix(C_BG, C_SURFACE, a));
        fill(304, vy + 112 - 112 * pct / 100, 4, 112 * pct / 100, mix(C_BG, C_ACCENT, a));
        rb->snprintf(buf, sizeof(buf), "%d", pct);
        text(306 - text_w(buf, F_CAP) / 2, vy + 114, buf, F_CAP, mix(C_BG, C_MUTED, a));
    }
    /* transport */
    {
        unsigned a = s_prog.p;
        int y = py + 132 + s_prog.dy;
        unsigned long el = id3 ? id3->elapsed : 0, len = id3 ? id3->length : 0;
        int fw = len ? (int)(272ull * el / len) : 0;
        fill(16, y, 272, 4, mix(C_BG, C_SURFACE, a));
        fill(16, y, fw, 4, mix(C_BG, C_ACCENT, a));
        rb->snprintf(buf, sizeof(buf), "%lu:%02lu", el / 60000, el / 1000 % 60);
        text(16, y + 10, buf, F_CAP, mix(C_BG, C_MUTED, a));
        unsigned long rem = len > el ? len - el : 0;
        rb->snprintf(buf, sizeof(buf), "-%lu:%02lu", rem / 60000, rem / 1000 % 60);
        text_right(288, y + 10, buf, F_CAP, mix(C_BG, C_MUTED, a));
    }
    /* quick settings */
    {
        unsigned a = s_quick.p;
        int y = py + 172 + s_quick.dy;
        rb->lcd_set_foreground(mix(C_BG, C_SEP, a));
        rb->lcd_hline(16, 303, y);
        for (int i = 0; i < 4; i++)
        {
            int x = 16 + i * 72;
            bool on = np_quick && i == np_chip;
            if (on)
                fill(x, y + 2, 72, 48, mix(C_BG, C_SEL, a));
            text(x + 8, y + (on ? 8 : 6), chip_label[i], F_CAP,
                 mix(C_BG, on ? C_ONSEL : C_MUTED, a));
            text(x + 8, y + (on ? 24 : 22), chip_vals[i][chip_val[i]], F_LIST,
                 mix(C_BG, on ? C_ONSEL : C_FG, a));
        }
    }
}

/* ---------- full frame ---------- */
static int np_visible_t(bool *opening)
{
    *opening = np_open;
    if (!np_anim)
        return np_open ? T_NP_OPEN : -1;
    return np_t;
}

static void draw_frame(void)
{
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);   /* clear_display skips in DRMODE_FG */

    int p = tr_on ? tr_p : 256;
    int d0 = tr_on ? tr_from : depth, d1 = tr_on ? tr_to : depth;

    /* title, slides 48 px per level */
    int tx = lerp(HOME_X - TITLE_STEP * d0, HOME_X - TITLE_STEP * d1, p);
    if (tx > -200)
        text(tx, 22, "Library", F_TITLE, C_FG);

    /* subtitles cross-fade: old out in the first half, new in the second */
    {
        int fo = clampi(256 - 2 * p, 0, 256), fi = clampi(2 * p - 256, 0, 256);
        if (d0 != d1 && fo > 0 && d0 < 3)
            text(HOME_X, 67, subtitles[d0], F_SUB, mix(C_BG, C_MUTED, fo));
        if (d1 < 3 && (d0 == d1 || fi > 0))
            text(HOME_X, 67, subtitles[d1], F_SUB, mix(C_BG, C_MUTED, d0 == d1 ? 256 : fi));
    }

    /* columns */
    int top = lerp(d0 == 3 ? SB_H : LIST_TOP, d1 == 3 ? SB_H : LIST_TOP, p);
    int last = MAX(d0, d1);
    for (int i = 0; i <= last && i < MAX_LEVELS; i++)
    {
        int xa, wa, xb, wb;
        slot(i, d0, &xa, &wa);
        slot(i, d1, &xb, &wb);
        int act = lerp(i == d0 ? 256 : 0, i == d1 ? 256 : 0, p);
        int anc = i == 0 ? lerp(d0 > 0 ? 256 : 0, d1 > 0 ? 256 : 0, p) : 256;
        draw_column(i, lerp(xa, xb, p), lerp(wa, wb, p), top, act, anc);
    }
    use_full();

    /* cover art */
    {
        int ax, ay, aw, ah, bx, by, bw, bh;
        art_rect(d0, &ax, &ay, &aw, &ah);
        art_rect(d1, &bx, &by, &bw, &bh);
        int x = lerp(ax, bx, p), y = lerp(ay, by, p), w = lerp(aw, bw, p), h = lerp(ah, bh, p);
        if (x < LCD_WIDTH)
        {
            fill(x, y, w, h, C_SURFACE);
            draw_note(x, MAX(y, 0), w, h + MIN(y, 0), C_MUTED);
        }
    }

    /* the panel slides under the status bar, which widens back to the
       full screen as the panel covers the cover art */
    int sbw = lerp(sb_width(d0), sb_width(d1), p);
    bool opening;
    int t = np_visible_t(&opening);
    if (t >= 0)
    {
        draw_np(t, opening);
        int pp = opening ? ease(t * 256 / 170) : 256 - ease(t * 256 / T_NP_CLOSE);
        sbw = lerp(sbw, LCD_WIDTH, pp);
    }
    draw_statusbar(sbw);

    if (show_fps)
    {
        char buf[40];
        unsigned long g = ov_gap_us ? ov_gap_us : 1;
        rb->snprintf(buf, sizeof(buf), "%lu fps  draw %lu.%lu ms", 1000000ul / g,
                     ov_draw_us / 1000, ov_draw_us / 100 % 10);
        use_full();
        fill(0, LCD_HEIGHT - 16, text_w(buf, F_CAP) + 8, 16, C_FG);
        text(4, LCD_HEIGHT - 15, buf, F_CAP, C_BG);
    }
}

/* ---------- navigation ---------- */
static void set_subtitle(int d)
{
    struct column *c = &cols[d];
    const char *noun = c->kind == K_ARTISTS ? "artists" : c->kind == K_ALBUMS ? "albums"
                     : c->kind == K_GENRES ? "genres" : c->kind == K_TRACKS ? "tracks" : "";
    if (c->kind == K_ROOT)
    {
        struct tagcache_stat *st = rb->tagcache_get_stat();
        if (st && st->ready)
            rb->snprintf(subtitles[d], sizeof(subtitles[d]), "%d tracks", st->total_entries);
        else
            rb->strlcpy(subtitles[d], "Database not ready", sizeof(subtitles[d]));
    }
    else if (c->kind == K_PANEL)
        rb->strlcpy(subtitles[d], "Settings", sizeof(subtitles[d]));
    else
        rb->snprintf(subtitles[d], sizeof(subtitles[d]), "%d %s", c->count, noun);
}

static void start_level(int to, const char *what)
{
    tr_from = depth;
    tr_to = to;
    tr_t0 = NOW_US();
    tr_on = true;
    tr_p = 0;
    depth = to;
    session_end();
    session_mark(what);
}

static void enter(void)
{
    struct column *c = &cols[depth];
    if (c->count == 0)
        return;
    if (c->kind == K_TRACKS)
    {
        /* play the album from here */
        if (rb->playlist_create(NULL, NULL) == 0)
        {
            for (int i = 0; i < c->count; i++)
                rb->playlist_insert_track(NULL, c->items[i].file, PLAYLIST_INSERT_LAST, false, false);
            rb->playlist_sync(NULL);
            rb->playlist_start(c->sel, 0, 0);
        }
        return;
    }
    if (depth >= MAX_LEVELS - 1)
        return;
    struct item *it = &c->items[c->sel];
    struct column *n = &cols[depth + 1];
    rb->memset(n, 0, sizeof(*n));
    n->ar = &arenas[depth + 1];

    if (c->kind == K_ROOT)
    {
        static const enum colkind next[] = { K_ARTISTS, K_ALBUMS, K_GENRES, K_PANEL };
        n->kind = next[c->sel];
        if (n->kind == K_PANEL)
        {
            n->items = prow_items;
            n->count = NPROWS;
            set_subtitle(depth + 1);
            start_level(depth + 1, "enter panel");
            return;
        }
    }
    else if (c->kind == K_ARTISTS || c->kind == K_GENRES)
    {
        n->kind = K_ALBUMS;
        n->filt_tag[0] = c->kind == K_ARTISTS ? tag_artist : tag_genre;
        n->filt_seek[0] = it->seek;
        n->nfilt = 1;
    }
    else if (c->kind == K_ALBUMS)
    {
        n->kind = K_TRACKS;
        n->filt_tag[0] = tag_album;
        n->filt_seek[0] = it->seek;
        n->nfilt = 1;
        if (c->nfilt && c->filt_tag[0] == tag_artist)
        {
            n->filt_tag[1] = tag_artist;
            n->filt_seek[1] = c->filt_seek[0];
            n->nfilt = 2;
        }
    }
    else
        return;

    unsigned long t0 = NOW_US();
    if (!load_column(n))
        return;
    unsigned long load_ms = (NOW_US() - t0) / 1000;
    set_subtitle(depth + 1);
    start_level(depth + 1, "enter");
    {
        static char what[16];
        rb->snprintf(what, sizeof(what), "enter %lums", load_ms);
        session_mark(what);
    }
}

static void move_sel(int dir)
{
    struct column *c = &cols[depth];
    int s = c->sel;
    do
        s += dir;
    while (s >= 0 && s < c->count && row_is_header(c, s));
    if (s < 0 || s >= c->count)
        return;
    if (c->sel != s && !cur_sess)
        session_mark("scroll");
    c->sel = s;
}

static void panel_select(void)
{
    struct prow *p = &prows[cols[depth].sel];
    switch (p->kind)
    {
        case P_SWITCH: p->val = !p->val; session_mark("switch"); break;
        case P_CHOICE: p->val = (p->val + 1) % (p->max + 1); session_mark("choice"); break;
        case P_SLIDER:
            editing = !editing;
            edit_from = edit_p;
            edit_t0 = NOW_US();
            session_end();
            session_mark(editing ? "edit open" : "edit close");
            break;
        default: break;
    }
}

static void np_toggle(bool open)
{
    if (np_open == open && !np_anim)
        return;
    np_open = open;
    np_anim = true;
    np_t0 = NOW_US();
    np_t = 0;
    np_quick = false;
    session_end();
    session_mark(open ? "np open" : "np close");
}

static void np_volume(int dir)
{
    int v = rb->global_status->volume + dir;
    v = clampi(v, rb->sound_min(SOUND_VOLUME), rb->sound_max(SOUND_VOLUME));
    rb->global_status->volume = v;
    rb->sound_set(SOUND_VOLUME, v);
}

/* ---------- per-frame update ---------- */
static bool update(unsigned long now)
{
    bool anim = false;

    if (tr_on)
    {
        int ms = (now - tr_t0) / 1000;
        tr_p = ease(ms * 256 / T_LEVEL);
        if (ms >= T_LEVEL) { tr_on = false; tr_p = 256; }
        anim = true;
    }
    if (np_anim)
    {
        np_t = (now - np_t0) / 1000;
        if (np_t >= (np_open ? T_NP_OPEN : T_NP_CLOSE)) { np_anim = false; }
        anim = true;
    }
    {
        int ms = (now - edit_t0) / 1000;
        int target = editing ? 256 : 0;
        if (edit_p != target)
        {
            int e = ease(ms * 256 / T_EDIT);
            edit_p = lerp(edit_from, target, e);
            if (ms >= T_EDIT) edit_p = target;
            anim = true;
        }
    }
    /* every visible column chases its target; exponential approach */
    static unsigned long last;
    int dt = last ? (int)((now - last) / 1000) : 16;
    last = now;
    int k = clampi(dt * 256 / (SCROLL_TAU + dt), 1, 256);
    for (int i = 0; i <= depth; i++)
    {
        struct column *c = &cols[i];
        int target = c->sel * 256;
        if (c->pos != target)
        {
            int diff = target - c->pos;
            int step = diff * k / 256;
            if (step == 0) step = diff > 0 ? 1 : -1;
            if (diff > -4 && diff < 4) step = diff;
            c->pos += step;
            anim = true;
        }
    }
    return anim;
}

/* ---------- input ---------- */
static bool menu_long, play_long;
static bool quit;

static void handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rep = b & BUTTON_REPEAT, rel = b & BUTTON_REL;
    bool np = np_open;

    if (base == BUTTON_SCROLL_FWD || base == BUTTON_SCROLL_BACK)
    {
        if (rel)
            return;
        int dir = base == BUTTON_SCROLL_FWD ? 1 : -1;
        if (np && np_quick)
            np_chip = clampi(np_chip + dir, 0, 3);
        else if (np)
            np_volume(dir);
        else if (editing)
        {
            struct prow *p = &prows[cols[depth].sel];
            p->val = clampi(p->val + dir, 0, p->max);
        }
        else
            move_sel(dir);
        return;
    }

    switch (base)
    {
        case BUTTON_MENU:
            if (rep && !menu_long)
            {
                menu_long = true;
                np_toggle(!np_open);
            }
            else if (rel)
            {
                if (!menu_long)
                {
                    if (np && np_quick) np_quick = false;
                    else if (np) np_toggle(false);
                    else if (editing) panel_select();
                    else if (depth > 0) start_level(depth - 1, "back");
                    else quit = true;
                }
                menu_long = false;
            }
            break;
        case BUTTON_SELECT:
            if (rel || rep)
                break;
            if (np && np_quick)
            {
                int v = chip_val[np_chip] + 1;
                chip_val[np_chip] = v < 4 && chip_vals[np_chip][v] ? v : 0;
            }
            else if (np)
            {
                np_quick = true;
                np_chip = 0;
            }
            else if (cols[depth].kind == K_PANEL)
                panel_select();
            else if (!tr_on)
                enter();
            break;
        case BUTTON_PLAY:
            if (rep && !play_long)
            {
                play_long = true;
                show_fps = !show_fps;
            }
            else if (rel)
            {
                if (!play_long && (rb->audio_status() & AUDIO_STATUS_PLAY))
                {
                    if (rb->audio_status() & AUDIO_STATUS_PAUSE) rb->audio_resume();
                    else rb->audio_pause();
                }
                play_long = false;
            }
            break;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            if (np && !rel && !rep && (rb->audio_status() & AUDIO_STATUS_PLAY))
            {
                if (base == BUTTON_LEFT) rb->audio_prev();
                else rb->audio_next();
            }
            break;
        default:
            if (rb->default_event_handler(b) == SYS_USB_CONNECTED)
                quit = true;
            break;
    }
}

/* ---------- setup ---------- */
static void load_fonts(void)
{
    for (int i = 0; i < F_COUNT; i++)
    {
        fonts[i] = rb->font_load(font_files[i]);
        if (fonts[i] < 0)
        {
            fonts[i] = FONT_UI;
            fonts_missing = true;
        }
        font_h[i] = rb->font_get(fonts[i])->height;
    }
}

static void unload_fonts(void)
{
    for (int i = 0; i < F_COUNT; i++)
        if (fonts[i] != FONT_UI)
            rb->font_unload(fonts[i]);
}

enum plugin_status plugin_start(const void *parameter)
{
    (void)parameter;
    size_t size;
    char *buf = rb->plugin_get_buffer(&size);
    size &= ~(size_t)15;
    /* level 1 holds the long lists (all artists / albums) */
    size_t share[MAX_LEVELS] = { 0, size / 2, size / 4, size / 4 - 16 };
    for (int i = 1; i < MAX_LEVELS; i++)
    {
        arenas[i].base = buf;
        arenas[i].size = share[i] & ~(size_t)15;
        buf += arenas[i].size;
    }

    rb->viewportmanager_theme_enable(SCREEN_MAIN, false, NULL);
    rb->viewport_set_defaults(&vp_full, SCREEN_MAIN);
    vp_full.x = vp_full.y = 0;
    vp_full.width = LCD_WIDTH;
    vp_full.height = LCD_HEIGHT;
    vp_full.font = FONT_UI;
    vp_clip = vp_full;
    rb->lcd_set_viewport(&vp_full);
    fb = vp_full.buffer->fb_ptr;
    fb_stride = vp_full.buffer->stride;
    load_fonts();

    for (int i = 0; i < NPROWS; i++)
        prow_items[i].name = prows[i].label;
    cols[0].kind = K_ROOT;
    cols[0].items = root_items;
    cols[0].count = ARRAYLEN(root_items);
    set_subtitle(0);
    if (fonts_missing)
        rb->strlcpy(subtitles[0], "Fonts missing: UI font", sizeof(subtitles[0]));

    bool dirty = true;
    long last_min = -1;
    while (!quit)
    {
        bool anim = tr_on || np_anim;
        for (int i = 0; i <= depth; i++)
            anim |= cols[i].pos != cols[i].sel * 256;
        anim |= edit_p != (editing ? 256 : 0);

        long b = anim ? rb->button_get(false) : rb->button_get_w_tmo(HZ / 2);
        while (b != BUTTON_NONE)
        {
            handle(b);
            dirty = true;
            b = rb->button_get(false);
        }
        if (quit)
            break;

        unsigned long now = NOW_US();
        anim = update(now);
        struct tm *tm = rb->get_time();
        if (tm && tm->tm_min != last_min)
        {
            last_min = tm->tm_min;
            dirty = true;
        }
        if (np_open && !np_anim)
            dirty = true;       /* elapsed time moves */

        if (anim || dirty)
        {
            unsigned long t0 = NOW_US();
            draw_frame();
            unsigned long t1 = NOW_US();
            rb->lcd_update();
            if (anim)
                session_frame(t0, t1 - t0);
            else
                session_end();
            dirty = false;
            if (np_open && !np_anim && !anim)
                rb->sleep(HZ / 4);
        }
        else
            session_end();
    }
    session_end();
    write_log();

    unload_fonts();
    rb->lcd_set_viewport(NULL);
    rb->viewportmanager_theme_undo(SCREEN_MAIN, true);
    return PLUGIN_OK;
}
