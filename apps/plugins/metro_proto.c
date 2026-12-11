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
     slides at its own pace, the active column's selection sits on a fixed
     focus line and opens its row's margins; the passive column sits lower,
     under a header block (context line + count), its labels flushed right.
   - A settings panel (demo values) with a switch, a slider that captures
     the wheel, a choice row and headers.
   - The Now Playing panel, opened by a long press on MENU, staggered in;
     the wheel sets the volume, shown as a radial gauge over the cover.

   Every frame is drawn in full straight into the framebuffer: lcd_update()
   copies it out to the DMA buffer, so the next frame can be drawn while the
   LCD is still being fed. Frame times are logged per animation to
   ROCKBOX_DIR/metro_proto.txt, with a breakdown of every frame that came
   late; a long press on PLAY toggles an fps overlay.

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
#define C_TRACK     LCD_RGBPACK(0xc4, 0xc4, 0xc4)
/* themes whose selection has no background keep their separators */
#define SEL_HIDES_SEPARATORS true

#define ROW_H       26      /* size.list.row */
#define ROW_SEL_H   32      /* size.list.row-selected */
#define ROW_EDIT_H  40      /* size.list.row-editing */
#define HEADER_H    22      /* size.list.header */
#define TEXT_INSET  4       /* space.list.text-inset */
#define SEL_INDENT  8       /* extra left margin of the selected label */
#define FOCUS_Y     120     /* layout.focus.y */
#define HOME_X      24      /* layout.home.x */
#define ROOT_W      168
#define PASSIVE_X   (-48)   /* layout.passive.x */
#define ACTIVE_X    136     /* layout.active.x */
#define COL_W       168     /* layout.column.width */
#define COL_STEP    (ACTIVE_X - PASSIVE_X)
#define WACTIVE_X   40      /* layout.active.wide.x */
#define WCOL_W      264     /* layout.column.wide.width */
#define PANEL_TOP   66      /* settings panel, under the title */
#define TITLE_Y     20
#define TITLE_STEP  48      /* layout.title.step */
#define HDR_Y       62      /* context line, under the title */
#define HDR_Y3      22      /* level 3: no title, the block moves up */
#define ART2_X      184     /* layout.art.l2.x */
#define ART2_Y      (-40)   /* layout.art.l2.y */
#define SPLIT_X     160     /* layout.pane.split */
#define SB_H        16      /* statusbar.height */
#define FADE_H      24      /* bg -> transparent band where lists get cut */

#define T_LEVEL     210     /* ms, enter / leave a level */
#define T_NP_OPEN   250
#define T_NP_CLOSE  200
#define T_EDIT      150
#define T_OPEN      140     /* selected row opening its margins */
#define T_VOL_SHOW  1200    /* volume gauge stays up after the last change */
#define T_VOL_FADE  300
#define SCROLL_TAU  60      /* ms, time constant of the list chasing its target */
#define HITCH_US    60000   /* a frame later than this gets its breakdown logged */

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
static unsigned long now_us;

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

/* the longest prefix of s that fits maxw, "..." appended when cut;
   returns the prefix length (-1: the whole string fits) */
static int fit_len(const char *s, int f, int maxw)
{
    static char tmp[256];
    if (text_w(s, f) <= maxw)
        return -1;
    int lo = 0, hi = MIN((int)rb->strlen(s), (int)sizeof(tmp) - 4);
    while (lo < hi)     /* largest n with width(s[0..n] + "...") <= maxw */
    {
        int n = (lo + hi + 1) / 2;
        rb->memcpy(tmp, s, n);
        rb->strlcpy(tmp + n, "...", 4);
        if (text_w(tmp, f) <= maxw)
            lo = n;
        else
            hi = n - 1;
    }
    while (lo > 0 && s[lo - 1] == ' ')
        lo--;
    return lo;
}

static const char *fitted(const char *s, int len)
{
    static char out[256];
    if (len < 0)
        return s;
    len = MIN(len, (int)sizeof(out) - 4);
    rb->memcpy(out, s, len);
    rb->strlcpy(out + len, "...", 4);
    return out;
}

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

/* 565 spread to 0x07E0F81F: 5 guard bits per field, alpha 0..32 */
#define M_GRB   0x07E0F81Ful
#define M_LO    0x07E0F81Ful
#define M_HI    0x07C0F83Ful
static inline uint32_t spread(unsigned c) { return (c | (c << 16)) & M_GRB; }

/* darken rows [y0, y1) towards black, k 0..32 = kept fraction / 32 */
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

/* background -> transparent band: row y0 is fully bg, y0+h untouched */
static void fade_band(int x0, int x1, int y0, int h)
{
    uint32_t b = spread(C_BG);
    x0 = clampi(x0, 0, LCD_WIDTH);
    x1 = clampi(x1, 0, LCD_WIDTH);
    for (int r = 0; r < h; r++)
    {
        int y = y0 + r;
        if (y < 0 || y >= LCD_HEIGHT)
            continue;
        uint32_t a = 32 * r / h;    /* kept fraction of the content */
        fb_data *d = fb + y * fb_stride;
        for (int x = x0; x < x1; x++)
        {
            uint32_t p = spread(d[x]);
            uint32_t o = ((((p - b) * a) >> 5) + b) & M_GRB;
            d[x] = (fb_data)(o | (o >> 16));
        }
    }
}

/* ---------- frame statistics ---------- */
#define MAX_SESSIONS 80
#define MAX_HITCHES  40
struct session {
    char what[16];
    int frames;
    unsigned long span_us, max_gap_us, draw_us, max_draw_us;
};
/* where the time went between two frames: the previous frame's draw and
   lcd_update, then outside our code, input, per-frame update, get_time */
struct seg { unsigned long draw, lcd, outside, input, update, clock; };
struct hitch {
    int session, frame;
    unsigned long gap;
    struct seg s;
    int audio, pl_index;
    unsigned long elapsed;
};
static struct session sessions[MAX_SESSIONS];
static struct hitch hitches[MAX_HITCHES];
static int nsessions, nhitches;
static struct session *cur_sess;
static unsigned long last_frame_us;
static const char *pending_what = "idle";
static bool show_fps;
static unsigned long ov_gap_us, ov_draw_us;
static struct seg seg_prev, seg_cur;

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
        if (gap > HITCH_US && nhitches < MAX_HITCHES)
        {
            struct hitch *h = &hitches[nhitches++];
            h->session = nsessions - 1;
            h->frame = cur_sess->frames;
            h->gap = gap;
            h->s = seg_cur;
            h->s.draw = seg_prev.draw;
            h->s.lcd = seg_prev.lcd;
            h->audio = rb->audio_status();
            h->pl_index = rb->playlist_get_display_index();
            struct mp3entry *id3 = (h->audio & AUDIO_STATUS_PLAY) ? rb->audio_current_track() : NULL;
            h->elapsed = id3 ? id3->elapsed : 0;
        }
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
    {
        nsessions--;        /* a single redraw is not an animation */
        while (nhitches > 0 && hitches[nhitches - 1].session >= nsessions)
            nhitches--;
    }
    cur_sess = NULL;
}

#define MS(us) (us) / 1000, (us) / 100 % 10
static void write_log(void)
{
    int fd = rb->open(ROCKBOX_DIR "/metro_proto.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    rb->fdprintf(fd, "metro_proto frame log (%s)\n", fonts_missing ?
                 "FONTS MISSING, UI font used" : "Red Hat Display");
    rb->fdprintf(fd, "#  what           frames  span_ms  fps   max_gap_ms  draw_avg_ms  draw_max_ms\n");
    for (int i = 0; i < nsessions; i++)
    {
        struct session *s = &sessions[i];
        int gaps = s->frames - 1;
        unsigned long fps10 = s->span_us ? (unsigned long)(10000000ull * gaps / s->span_us) : 0;
        unsigned long avg = s->draw_us / s->frames;
        rb->fdprintf(fd, "%-2d %-14s %6d %8lu %3lu.%lu %8lu.%lu %9lu.%lu %10lu.%lu\n",
                     i, s->what, s->frames, s->span_us / 1000, fps10 / 10, fps10 % 10,
                     MS(s->max_gap_us), MS(avg), MS(s->max_draw_us));
    }
    rb->fdprintf(fd, "\nlate frames (gap > %d ms), ms: gap = draw + lcd_update + outside + input + update + get_time\n",
                 HITCH_US / 1000);
    for (int i = 0; i < nhitches; i++)
    {
        struct hitch *h = &hitches[i];
        rb->fdprintf(fd, "#%d frame %d: %lu.%lu = %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu"
                         "  audio %x, track %d at %lu.%lus\n",
                     h->session, h->frame, MS(h->gap), MS(h->s.draw), MS(h->s.lcd),
                     MS(h->s.outside), MS(h->s.input), MS(h->s.update), MS(h->s.clock),
                     h->audio, h->pl_index, h->elapsed / 1000, h->elapsed / 100 % 10);
    }
    if (!nhitches)
        rb->fdprintf(fd, "none\n");
    rb->close(fd);
}

/* ---------- data ---------- */
enum colkind { K_ROOT, K_ARTISTS, K_ALBUMS, K_GENRES, K_TRACKS, K_PANEL };

struct item {
    const char *name;
    const char *file;       /* tracks */
    int32_t seek;           /* tag file position, for filters */
    int sort;
    short fit_w, fit_len;   /* cached ellipsis for the last max width */
};

struct arena { char *base; size_t size, items_used, str_used; };

struct column {
    enum colkind kind;
    struct item *items;
    int count;
    int sel;                /* target row */
    int pos;                /* animated row position, 1/256 */
    /* the selected row opens its margins over time, the previous one
       closes: both run on the clock, not on the list's position */
    int open_row, open_p, close_row, close_p;
    int filt_tag[2];
    int32_t filt_seek[2];
    int nfilt;
    struct arena *ar;
};

/* header block under the title: context (2 lines max) and a count */
struct header {
    char ctx[2][64];
    int lines;
    char count[32];
};

#define MAX_LEVELS 4
static struct column cols[MAX_LEVELS];
static struct arena arenas[MAX_LEVELS];
static struct header hdrs[MAX_LEVELS];
static int depth;           /* current level */

static struct item root_items[] = {
    { "Artist", NULL, 0, 0, 0, 0 }, { "Album", NULL, 0, 0, 0, 0 },
    { "Genre", NULL, 0, 0, 0, 0 },  { "Settings", NULL, 0, 0, 0, 0 },
};
static const char *const root_ctx[] = { "by artist", "by album", "by genre", "" };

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
        rb->memset(it, 0, sizeof(*it));
        it->name = arena_str(a, tcs.result);
        it->seek = tcs.result_seek;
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
    rb->qsort(c->items, c->count, sizeof(struct item),
              c->kind == K_TRACKS ? cmp_track : cmp_name);
    return c->count > 0;
}

/* ---------- rows ---------- */
static bool row_is_header(const struct column *c, int k)
{
    return c->kind == K_PANEL && prows[k].kind == P_HEADER;
}

/* how much the selection box covers row k at the animated position */
static int row_cover(const struct column *c, int k)
{
    int d = k * 256 - c->pos;
    if (d < 0) d = -d;
    return row_is_header(c, k) ? 0 : clampi(256 - d, 0, 256);
}

/* how open row k's margins are, 0..256, eased */
static int row_open(const struct column *c, int k)
{
    if (k == c->open_row) return ease(c->open_p);
    if (k == c->close_row) return ease(c->close_p);
    return 0;
}

static int row_h(const struct column *c, int k)
{
    if (row_is_header(c, k))
        return HEADER_H;
    int o = row_open(c, k);
    int h = ROW_H + (ROW_SEL_H - ROW_H) * o / 256;
    if (c->kind == K_PANEL && k == c->sel && prows[k].kind == P_SLIDER)
        h += (ROW_EDIT_H - ROW_SEL_H) * edit_p / 256;
    return h;
}

static void select_row(struct column *c, int s)
{
    if (s == c->open_row)
        return;
    int prev = c->open_row, prev_p = c->open_p;
    c->open_p = s == c->close_row ? c->close_p : 0;
    c->close_row = prev;
    c->close_p = prev_p;
    c->open_row = s;
    c->sel = s;
}

/* ---------- header blocks ---------- */
static int hdr_x(int d) { return d == 3 ? 12 : HOME_X; }
static int hdr_y(int d) { return d == 3 ? HDR_Y3 : HDR_Y; }
static int hdr_w(int d)
{
    return d == 0 ? LCD_WIDTH - 2 * HOME_X : d == 3 ? SPLIT_X - 20 : ACTIVE_X - HOME_X - 12;
}
static int hdr_bottom(int d)
{
    const struct header *h = &hdrs[d];
    if (!h->lines && !h->count[0])
        return TITLE_Y + font_h[F_TITLE];
    return hdr_y(d) + h->lines * font_h[F_LIST] + 2 + font_h[F_SUB];
}

/* word wrap on 2 lines, the second one cut with "..." */
static void wrap2(const char *s, int f, int w, char l[2][64], int *lines)
{
    char tmp[64];
    rb->strlcpy(tmp, s, sizeof(tmp));
    *lines = tmp[0] ? 1 : 0;
    l[1][0] = '\0';
    if (text_w(tmp, f) <= w)
    {
        rb->strlcpy(l[0], tmp, 64);
        return;
    }
    int cut = -1;
    for (int i = 0; tmp[i]; i++)
    {
        if (tmp[i] != ' ')
            continue;
        tmp[i] = '\0';
        bool fits = text_w(tmp, f) <= w;
        tmp[i] = ' ';
        if (!fits)
            break;
        cut = i;
    }
    if (cut < 0)    /* one long word: cut it on line 1 */
    {
        rb->strlcpy(l[0], fitted(tmp, fit_len(tmp, f, w)), 64);
        return;
    }
    tmp[cut] = '\0';
    rb->strlcpy(l[0], tmp, 64);
    const char *rest = tmp + cut + 1;
    rb->strlcpy(l[1], fitted(rest, fit_len(rest, f, w)), 64);
    *lines = 2;
}

static void set_header(int d, const char *ctx, const char *count)
{
    struct header *h = &hdrs[d];
    wrap2(ctx, F_LIST, hdr_w(d), h->ctx, &h->lines);
    rb->strlcpy(h->count, count, sizeof(h->count));
}

/* ---------- layout per level ---------- */
static bool panel_at(int d) { return d > 0 && cols[d].kind == K_PANEL; }

struct slotpos { int x, w, top, focus, anchor, pas; };

static struct slotpos slot(int i, int d)
{
    struct slotpos s;
    int ptop = hdr_bottom(d) + 6;
    s.w = i == 0 ? ROOT_W : COL_W;
    s.top = SB_H;
    s.focus = FOCUS_Y;
    s.anchor = 256;             /* selection centred on the focus line */
    s.pas = i < d ? 256 : 0;    /* passive: labels flushed right */
    if (i < d)
    {
        s.top = ptop;
        s.focus = ptop + 22;
    }
    if (d == 0)
    {
        s.x = i == 0 ? HOME_X : LCD_WIDTH + 8;
        if (i == 0)
        {
            s.top = hdr_bottom(0) + 4;
            s.anchor = 0;       /* the root stays put, its selection moves */
        }
        return s;
    }
    if (panel_at(d))
    {
        s.x = i == d ? WACTIVE_X : i < d ? -(ROOT_W + 16) : LCD_WIDTH + 8;
        if (i == d) { s.w = WCOL_W; s.top = PANEL_TOP; }
        return s;
    }
    if (d == 3)
    {
        if (i == 3) { s.x = 8; s.w = SPLIT_X - 16; s.top = hdr_bottom(3) + 4; }
        else s.x = PASSIVE_X - COL_STEP * (3 - i);
        return s;
    }
    if (i == d)
        s.x = ACTIVE_X;
    else if (i < d)
        s.x = PASSIVE_X - COL_STEP * (d - 1 - i);
    else
        s.x = LCD_WIDTH + 8;
    return s;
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
static unsigned long vol_t0;
static bool vol_shown;

static int vol_vis(void)
{
    if (!vol_shown)
        return 0;
    unsigned long ms = (now_us - vol_t0) / 1000;
    if (ms < T_VOL_SHOW)
        return 256;
    return clampi(256 - (int)(ms - T_VOL_SHOW) * 256 / T_VOL_FADE, 0, 256);
}

/* ---------- drawing: widgets ---------- */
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

/* ---------- drawing: lists ---------- */
static void draw_panel_row(struct column *c, int k, int ox, int y, int w, int h,
                           int cover, int open)
{
    struct prow *p = &prows[k];
    char buf[24];
    unsigned fg = mix(C_FG, C_ONSEL, cover), muted = mix(C_MUTED, C_ONSEL, cover);
    bool on = cover > 128;
    int lx = ox + TEXT_INSET + SEL_INDENT * open / 256;
    int ty = y + (h - font_h[F_LIST]) / 2;
    int xr = ox + w - 8;

    if (p->kind == P_HEADER)
    {
        text(ox + TEXT_INSET, y + 8, p->label, F_CAP, C_MUTED);
        return;
    }
    if (k == c->sel && p->kind == P_SLIDER && edit_p > 128)
    {
        text(lx, y + 3, p->label, F_CAP, fg);
        rb->snprintf(buf, sizeof(buf), "%d min", p->val * 5);
        text_right(xr, y + 17, buf, F_LIST, fg);
        draw_slider(lx, y + 19, w - 72 - (lx - ox), p->val * 256 / p->max, on, true);
        return;
    }
    text(lx, ty, p->label, F_LIST, fg);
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
}

static void draw_column(int i, struct slotpos s, int act)
{
    struct column *c = &cols[i];
    if (s.x >= LCD_WIDTH || s.x + s.w <= 0 || c->count == 0)
        return;
    use_clip(0, s.top, LCD_WIDTH, LCD_HEIGHT - s.top);
    int ox = s.x - clip_x, w = s.w;

    /* row tops around the animated position */
    int a = clampi(c->pos >> 8, 0, c->count - 1);
    int f = c->pos & 255;
    int ha = row_h(c, a);
    int hb = a + 1 < c->count ? row_h(c, a + 1) : ha;
    int top_a;
    {
        int centred = s.focus - ha / 2 - f * (ha + hb) / 2 / 256;
        int anchored = s.top + 4;     /* row 0 top for the root at rest */
        for (int k = 0; k < a; k++)
            anchored += row_h(c, k);
        top_a = lerp(anchored, centred, s.anchor);
    }
    top_a -= clip_y;

    /* the selection box slides from row to row */
    int by = top_a + f * ha / 256, bh = lerp(ha, hb, f);
    if (row_is_header(c, a)) { by = top_a + ha; bh = hb; }
    fill(ox, by, w, bh, mix(C_PASSIVE, C_SEL, act));

    /* walk up to the first visible row */
    int k = a, y = top_a;
    while (k > 0 && y > -ROW_SEL_H)
    {
        k--;
        y -= row_h(c, k);
    }
    bool cut = y < 0;           /* a row runs up past the cut edge */
    for (; k < c->count && y < LCD_HEIGHT - clip_y; y += row_h(c, k), k++)
    {
        int h = row_h(c, k);
        int cover = row_cover(c, k) * act / 256;
        int open = row_open(c, k);

        /* separators: hidden where they touch or cross the box */
        if (!SEL_HIDES_SEPARATORS || y < by - 1 || y > by + bh + 1)
        {
            if (!row_is_header(c, k))
            {
                rb->lcd_set_foreground(C_SEP);
                rb->lcd_hline(ox, ox + w - 1, y);
            }
        }
        if (c->kind == K_PANEL)
        {
            draw_panel_row(c, k, ox, y, w, h, cover, open);
            continue;
        }

        /* label: left with the selection's indent when active, flushed
           right when passive, cut with "..." when too long */
        struct item *it = &c->items[k];
        int indent = SEL_INDENT * open / 256 * (256 - s.pas) / 256;
        int maxw = w - 2 * TEXT_INSET - indent;
        if (it->fit_w != maxw)
        {
            it->fit_w = maxw;
            it->fit_len = fit_len(it->name, F_LIST, maxw);
        }
        const char *label = fitted(it->name, it->fit_len);
        int tw = text_w(label, F_LIST);
        int lx = lerp(TEXT_INSET + indent, w - TEXT_INSET - tw, s.pas);
        text(ox + lx, y + (h - font_h[F_LIST]) / 2, label, F_LIST, mix(C_FG, C_ONSEL, cover));
    }
    use_full();
    /* soft edge where the list is cut */
    if (cut)
        fade_band(s.x, s.x + s.w, s.top, FADE_H);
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
        if (st & AUDIO_STATUS_PAUSE)
        {
            fill(8, 4, 2, 8, C_FG);
            fill(12, 4, 2, 8, C_FG);
        }
        else
        {
            rb->lcd_set_foreground(C_FG);
            for (int i = 0; i < 4; i++)
            {
                rb->lcd_vline(8 + i * 2, 4 + i, 11 - i);
                rb->lcd_vline(9 + i * 2, 4 + i, 11 - i);
            }
        }
    }
    /* battery, percentage, time: right-aligned to the bar's own width */
    int lvl = clampi(rb->battery_level(), 0, 100);
    int bx = w - 28;
    rb->lcd_set_foreground(C_FG);
    rb->lcd_drawrect(bx, 3, 18, 10);
    fill(bx + 18, 6, 2, 4, C_FG);
    fill(bx + 2, 5, 14 * lvl / 100, 6, C_FG);
    rb->snprintf(buf, sizeof(buf), "%d%%", lvl);
    text_right(bx - 4, 1, buf, F_CAP, C_FG);
    rb->snprintf(buf, sizeof(buf), "%02d:%02d", tm ? tm->tm_hour : 0, tm ? tm->tm_min : 0);
    text_right(bx - 4 - text_w("100%", F_CAP) - 6, 1, buf, F_CAP, C_FG);
}

/* title per level: a muted prefix then the name ("Settings General") */
static void title_of(int d, const char **pre, const char **name)
{
    *pre = "";
    *name = "Library";
    if (panel_at(d))
    {
        *pre = "Settings ";
        *name = "General";
    }
}

static void draw_title(int x, int d, int alpha)
{
    const char *pre, *name;
    title_of(d, &pre, &name);
    if (pre[0])
    {
        text(x, TITLE_Y, pre, F_TITLE, mix(C_BG, C_MUTED, alpha));
        x += text_w(pre, F_TITLE);
    }
    text(x, TITLE_Y, name, F_TITLE, mix(C_BG, C_FG, alpha));
}

static void draw_header(int d, int x, int y, int alpha)
{
    const struct header *h = &hdrs[d];
    for (int l = 0; l < h->lines; l++)
        text(x, y + l * font_h[F_LIST], h->ctx[l], F_LIST, mix(C_BG, C_FG, alpha));
    if (h->count[0])
        text(x, y + h->lines * font_h[F_LIST] + 2, h->count, F_SUB, mix(C_BG, C_MUTED, alpha));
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

/* integer atan2: angle clockwise from 12 o'clock, 1024 per turn */
static const unsigned char atan_tab[65] = {
    0, 3, 5, 8, 10, 13, 15, 18, 20, 23, 25, 28, 30, 33, 35, 38, 40, 42, 45, 47,
    49, 52, 54, 56, 58, 61, 63, 65, 67, 69, 71, 74, 76, 78, 80, 82, 84, 85, 87,
    89, 91, 93, 95, 96, 98, 100, 102, 103, 105, 106, 108, 110, 111, 113, 114,
    116, 117, 119, 120, 121, 123, 124, 125, 127, 128,
};
static int angle_cw(int dx, int dy)
{
    int ax = dx < 0 ? -dx : dx, ay = dy < 0 ? -dy : dy;
    int a;      /* angle from the vertical axis in the first quadrant, 0..256 */
    if (ay >= ax)
        a = ay ? atan_tab[ax * 64 / ay] : 0;
    else
        a = 256 - atan_tab[ay * 64 / ax];
    if (dx >= 0 && dy < 0) return a;            /* upper right */
    if (dx >= 0) return 512 - a;                /* lower right */
    if (dy >= 0) return 512 + a;                /* lower left */
    return 1024 - a;                            /* upper left */
}

/* the ring's pixels, computed once: offset, edge coverage, angle */
#define RING_RO 44
#define RING_RI 38
struct ringpx { signed char x, y; unsigned char cov; short u; };
static struct ringpx ring[2600];
static int nring;

static void ring_init(void)
{
    const int ro = RING_RO, ri = RING_RI;
    for (int y = -ro - 1; y <= ro; y++)
        for (int x = -ro - 1; x <= ro; x++)
        {
            /* pixel centre at (x + .5, y + .5), in half pixels */
            int px = 2 * x + 1, py = 2 * y + 1;
            int d2 = px * px + py * py;                 /* 4 r^2 */
            int co = (4 * ro * ro - d2) * 64 / (4 * ro) + 128;  /* outer edge coverage */
            int ci = (d2 - 4 * ri * ri) * 64 / (4 * ri) + 128;  /* inner edge */
            int cov = clampi(MIN(co, ci), 0, 255);
            if (!cov)
                continue;
            int a = angle_cw(px, py);
            int u = a >= 640 ? a : a + 1024;            /* unwrap from 7:30 */
            if (u > 640 + 768 || nring >= (int)ARRAYLEN(ring))
                continue;                               /* the gap at 6 o'clock */
            ring[nring++] = (struct ringpx){ x, y, cov, u };
        }
}

/* a 270 degree ring, 7:30 to 4:30, filled up to pct; vis 0..256 */
static void draw_gauge(int cx, int cy, int pct, int vis)
{
    int lim = 640 + 768 * pct / 100;
    uint32_t on = spread(C_ACCENT), off = spread(C_TRACK);
    for (int i = 0; i < nring; i++)
    {
        const struct ringpx *r = &ring[i];
        int x = cx + r->x, y = cy + r->y;
        if ((unsigned)x >= LCD_WIDTH || (unsigned)y >= LCD_HEIGHT)
            continue;
        uint32_t a = (uint32_t)(r->cov * vis) >> 11;    /* 0..32 */
        fb_data *d = fb + y * fb_stride + x;
        uint32_t b = spread(*d), c = r->u <= lim ? on : off;
        uint32_t o = ((((c - b) * a) >> 5) + b) & M_GRB;
        *d = (fb_data)(o | (o >> 16));
    }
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
    char buf[32];

    /* art; turning the wheel fades it and brings up the volume ring */
    {
        int a = s_art.p, vv = vol_vis();
        int y = py + 8 + s_art.dy;
        int cov = a * (256 - vv / 2) / 256;
        fill(16, y, 112, 112, mix(C_BG, C_SURFACE, cov));
        draw_note(16, y, 112, 112, mix(C_BG, C_MUTED, a * (256 - vv) / 256));
        if (vv)
        {
            int vmin = rb->sound_min(SOUND_VOLUME), vmax = rb->sound_max(SOUND_VOLUME);
            int pct = (rb->global_status->volume - vmin) * 100 / (vmax - vmin);
            draw_gauge(72, y + 56, pct, vv * a / 256);
            rb->snprintf(buf, sizeof(buf), "%d", pct);
            text(72 - text_w(buf, F_HEAD) / 2, y + 56 - font_h[F_HEAD] / 2, buf, F_HEAD,
                 mix(C_BG, C_FG, vv * a / 256));
        }
    }
    /* metadata */
    {
        unsigned a = s_meta.p;
        int y = py + 8 + s_meta.dy;
        char l[2][64];
        int lines;
        const char *title = id3 && id3->title ? id3->title : id3 ? rb->strrchr(id3->path, '/') + 1 : "Nothing playing";
        wrap2(title, F_HEAD, 164, l, &lines);
        for (int i = 0; i < lines; i++, y += font_h[F_HEAD])
            text(140, y, l[i], F_HEAD, mix(C_BG, C_FG, a));
        y += 2;
        if (id3)
        {
            const char *ar = id3->artist ? id3->artist : "", *al = id3->album ? id3->album : "";
            text(140, y, fitted(ar, fit_len(ar, F_SUB, 164)), F_SUB, mix(C_BG, C_FG, a));
            y += font_h[F_SUB] + 2;
            text(140, y, fitted(al, fit_len(al, F_SUB, 164)), F_SUB, mix(C_BG, C_MUTED, a));
            y += font_h[F_SUB] + 8;
            rb->snprintf(buf, sizeof(buf), "%d of %d", rb->playlist_get_display_index(), rb->playlist_amount());
            text(140, y, buf, F_CAP, mix(C_BG, C_MUTED, a));
        }
    }
    /* transport */
    {
        unsigned a = s_prog.p;
        int y = py + 132 + s_prog.dy;
        unsigned long el = id3 ? id3->elapsed : 0, len = id3 ? id3->length : 0;
        int fw = len ? (int)(288ull * el / len) : 0;
        fill(16, y, 288, 4, mix(C_BG, C_SURFACE, a));
        fill(16, y, fw, 4, mix(C_BG, C_ACCENT, a));
        rb->snprintf(buf, sizeof(buf), "%lu:%02lu", el / 60000, el / 1000 % 60);
        text(16, y + 10, buf, F_CAP, mix(C_BG, C_MUTED, a));
        unsigned long rem = len > el ? len - el : 0;
        rb->snprintf(buf, sizeof(buf), "-%lu:%02lu", rem / 60000, rem / 1000 % 60);
        text_right(304, y + 10, buf, F_CAP, mix(C_BG, C_MUTED, a));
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

static int title_x(int d) { return d == 3 ? -240 : HOME_X - TITLE_STEP * d; }

static void draw_frame(void)
{
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);   /* clear_display skips in DRMODE_FG */

    int p = tr_on ? tr_p : 256;
    int d0 = tr_on ? tr_from : depth, d1 = tr_on ? tr_to : depth;
    int fo = d0 != d1 ? clampi(256 - 2 * p, 0, 256) : 0;          /* old fades out */
    int fi = d0 != d1 ? clampi(2 * p - 256, 0, 256) : 256;        /* new fades in */

    /* columns, each between its slot at the old and the new level */
    int last = MAX(d0, d1);
    for (int i = 0; i <= last && i < MAX_LEVELS; i++)
    {
        struct slotpos a = slot(i, d0), b = slot(i, d1), s;
        s.x = lerp(a.x, b.x, p);
        s.w = lerp(a.w, b.w, p);
        s.top = lerp(a.top, b.top, p);
        s.focus = lerp(a.focus, b.focus, p);
        s.anchor = lerp(a.anchor, b.anchor, p);
        s.pas = lerp(a.pas, b.pas, p);
        int act = lerp(i == d0 ? 256 : 0, i == d1 ? 256 : 0, p);
        draw_column(i, s, act);
    }

    /* title slides 48 px per level; it cross-fades when its text changes */
    {
        int tx = lerp(title_x(d0), title_x(d1), p);
        const char *pa, *na, *pb, *nb;
        title_of(d0, &pa, &na);
        title_of(d1, &pb, &nb);
        bool same = !rb->strcmp(pa, pb) && !rb->strcmp(na, nb);
        if (same)
            draw_title(tx, d1, 256);
        else
        {
            if (fo) draw_title(tx, d0, fo);
            if (fi) draw_title(tx, d1, fi);
        }
    }
    /* header blocks: old out in the first half, new in the second */
    {
        int x = lerp(hdr_x(d0), hdr_x(d1), p), y = lerp(hdr_y(d0), hdr_y(d1), p);
        if (fo) draw_header(d0, x, y, fo);
        if (fi) draw_header(d1, x, y, fi);
    }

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
static void header_for(int d)
{
    struct column *c = &cols[d];
    char count[32];
    const char *noun = c->kind == K_ARTISTS ? "artists" : c->kind == K_ALBUMS ? "albums"
                     : c->kind == K_GENRES ? "genres" : "tracks";
    if (c->kind == K_ROOT)
    {
        struct tagcache_stat *st = rb->tagcache_get_stat();
        if (st && st->ready)
            rb->snprintf(count, sizeof(count), "%d tracks", st->total_entries);
        else
            rb->strlcpy(count, "Database not ready", sizeof(count));
        set_header(d, fonts_missing ? "Fonts missing: UI font" : "All music", count);
        return;
    }
    if (c->kind == K_PANEL)
    {
        set_header(d, "", "");
        return;
    }
    rb->snprintf(count, sizeof(count), "%d %s", c->count, noun);
    /* the context: how the column was reached, or what it belongs to */
    const struct column *up = &cols[d - 1];
    const char *ctx = up->kind == K_ROOT ? root_ctx[up->sel] : up->items[up->sel].name;
    set_header(d, ctx, count);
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

static void reset_column(struct column *n, int level)
{
    rb->memset(n, 0, sizeof(*n));
    n->ar = &arenas[level];
    n->open_row = 0;
    n->open_p = 256;
    n->close_row = -1;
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
    reset_column(n, depth + 1);

    if (c->kind == K_ROOT)
    {
        static const enum colkind next[] = { K_ARTISTS, K_ALBUMS, K_GENRES, K_PANEL };
        n->kind = next[c->sel];
        if (n->kind == K_PANEL)
        {
            n->items = prow_items;
            n->count = NPROWS;
            header_for(depth + 1);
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
    header_for(depth + 1);
    start_level(depth + 1, "enter");
    static char what[16];
    rb->snprintf(what, sizeof(what), "enter %lums", load_ms);
    session_mark(what);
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
    select_row(c, s);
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
    vol_shown = false;
    session_end();
    session_mark(open ? "np open" : "np close");
}

static void np_volume(int dir)
{
    int v = rb->global_status->volume + dir;
    v = clampi(v, rb->sound_min(SOUND_VOLUME), rb->sound_max(SOUND_VOLUME));
    rb->global_status->volume = v;
    rb->sound_set(SOUND_VOLUME, v);
    if (!vol_shown || vol_vis() == 0)
        session_mark("volume");
    vol_shown = true;
    vol_t0 = NOW_US();
}

/* ---------- per-frame update ---------- */
static bool update(unsigned long now)
{
    static unsigned long last;
    int dt = last ? (int)((now - last) / 1000) : 16;
    last = now;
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
        if (np_t >= (np_open ? T_NP_OPEN : T_NP_CLOSE))
            np_anim = false;
        anim = true;
    }
    {
        int ms = (now - edit_t0) / 1000;
        int target = editing ? 256 : 0;
        if (edit_p != target)
        {
            edit_p = lerp(edit_from, target, ease(ms * 256 / T_EDIT));
            if (ms >= T_EDIT) edit_p = target;
            anim = true;
        }
    }
    if (vol_shown)
    {
        if (vol_vis() == 0) vol_shown = false;
        anim = true;
    }
    /* each column chases its target (exponential approach), and its
       selected row opens on its own clock */
    int k = clampi(dt * 256 / (SCROLL_TAU + dt), 1, 256);
    int step = clampi(dt * 256 / T_OPEN, 1, 256);
    for (int i = 0; i <= depth; i++)
    {
        struct column *c = &cols[i];
        int target = c->sel * 256;
        if (c->pos != target)
        {
            int diff = target - c->pos;
            int s = diff * k / 256;
            if (s == 0) s = diff > 0 ? 1 : -1;
            if (diff > -4 && diff < 4) s = diff;
            c->pos += s;
            anim = true;
        }
        if (c->open_p < 256) { c->open_p = MIN(256, c->open_p + step); anim = true; }
        if (c->close_row >= 0)
        {
            c->close_p = MAX(0, c->close_p - step);
            if (c->close_p == 0) c->close_row = -1;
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
    ring_init();

    for (int i = 0; i < NPROWS; i++)
        prow_items[i].name = prows[i].label;
    reset_column(&cols[0], 0);
    cols[0].kind = K_ROOT;
    cols[0].items = root_items;
    cols[0].count = ARRAYLEN(root_items);
    header_for(0);

    bool dirty = true;
    long last_min = -1;
    unsigned long t_end = NOW_US();     /* end of the previous loop's work */
    while (!quit)
    {
        bool anim = tr_on || np_anim || vol_shown;
        for (int i = 0; i <= depth; i++)
            anim |= cols[i].pos != cols[i].sel * 256 || cols[i].open_p < 256
                    || cols[i].close_row >= 0;
        anim |= edit_p != (editing ? 256 : 0);
        if (!anim)
            session_end();      /* idle: the next movement is a new animation */
        long b = anim ? rb->button_get(false) : rb->button_get_w_tmo(HZ / 2);
        unsigned long t_in = NOW_US();
        while (b != BUTTON_NONE)
        {
            handle(b);
            dirty = true;
            b = rb->button_get(false);
        }
        if (quit)
            break;

        unsigned long t_up = NOW_US();
        now_us = t_up;
        anim = update(t_up);
        unsigned long t_clk = NOW_US();
        struct tm *tm = rb->get_time();
        if (tm && tm->tm_min != last_min)
        {
            last_min = tm->tm_min;
            dirty = true;
        }
        if (np_open && !np_anim)
            dirty = true;       /* elapsed time moves */

        unsigned long t0 = NOW_US();
        seg_cur.outside = t_in - t_end;
        seg_cur.input = t_up - t_in;
        seg_cur.update = t_clk - t_up;
        seg_cur.clock = t0 - t_clk;
        if (anim || dirty)
        {
            draw_frame();
            unsigned long t1 = NOW_US();
            rb->lcd_update();
            unsigned long t2 = NOW_US();
            if (anim)
                session_frame(t0, t1 - t0);
            else
                session_end();
            seg_prev.draw = t1 - t0;
            seg_prev.lcd = t2 - t1;
            dirty = false;
            if (np_open && !np_anim && !anim)
                rb->sleep(HZ / 4);
            else
                rb->yield();    /* threads are cooperative: let playback run */
        }
        else
        {
            session_end();
            seg_prev.draw = seg_prev.lcd = 0;
        }
        t_end = NOW_US();
    }
    session_end();
    write_log();

    unload_fonts();
    rb->lcd_set_viewport(NULL);
    rb->viewportmanager_theme_undo(SCREEN_MAIN, true);
    return PLUGIN_OK;
}
