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

/* The playlists: the core's catalog of .m3u files, their rows (the
   first two tracks' covers, in the order the file lists them), the
   tracks of one, and making them -- new, renamed, appended to,
   reordered, deleted.

   A playlist is a file of paths, which the database may or may not
   know: a row's cover comes from a pass over the database matching
   those paths, hashed, never a lookup per line. */

/* A row and a list of them: what a panel row, a menu row and a list
   row share -- their text, their thumbnail, their check and state
   marks -- and the column that stacks them, with the stagger that
   brings a list in.

   Nothing here owns state: a row is drawn from its column and the
   frame's slot, so these read the live lists and never write them. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/art.h"
#include "shell/chrome.h"
#include "shell/layout.h"
#include "shell/loaders.h"
#include "shell/playlists.h"
#include "shell/queue.h"
#include "shell/widgets.h"
#include "shell/rows.h"
#include "shell/eq.h"
#include "shell/stats.h"

/* ---------- drawing: lists ---------- */
unsigned long info_free_kib, info_size_kib;   /* read as General opens */

/* kib in MB under a GB, then in GB, one decimal under 100 */
void fmt_size(char *buf, size_t n, unsigned long kib)
{
    unsigned long t = (unsigned long)((unsigned long long)kib * 10 / (1024 * 1024));
    if (t < 10)
        rb->snprintf(buf, n, "%lu MB", (kib + 512) / 1024);
    else if (t < 1000)
        rb->snprintf(buf, n, "%lu.%lu GB", t / 10, t % 10);
    else
        rb->snprintf(buf, n, "%lu GB", (t + 5) / 10);
}

static void fmt_hm(char *buf, size_t n, int min)
{
    if (min < 60)
        rb->snprintf(buf, n, "%d min", min);
    else
        rb->snprintf(buf, n, "%d h %d min", min / 60, min % 60);
}

/* an About row's value, as of this frame */
const char *info_value(int id, char *buf, size_t n)
{
    char a[16], b[16];
    switch (id)
    {
        case INFO_VERSION:
            rb->snprintf(buf, n, "Chantecler %s", rb->rbversion);
            return buf;
        case INFO_STORAGE:
            fmt_size(a, sizeof(a), info_free_kib);
            fmt_size(b, sizeof(b), info_size_kib);
            rb->snprintf(buf, n, "%s free of %s", a, b);
            return buf;
        default:    /* INFO_BATTERY */
        {
            int pct = rb->battery_level();
            if (pct < 0)
                return "Unknown";
            if (rb->charging_state())
                rb->snprintf(buf, n, "%d%% · Charging", pct);
            else
            {
                fmt_hm(a, sizeof(a), rb->battery_time());
                rb->snprintf(buf, n, "%d%% · %s left", pct, a);
            }
            return buf;
        }
    }
}

/* ---------- a row: what panel, menu and list rows share ---------- */
/* a row's colour: base, turned to the selection's ink as the box covers
   it (0..256), faded in by al */
static unsigned row_ink(unsigned base, int cover, int al)
{
    return mix(C_BG, mix(base, C_ONSEL, cover), al);
}

/* a row's label cut with "..." to maxw in fnt; measured once a width and
   weight, the cut kept in the item */
static const char *row_fit(struct item *it, int fnt, int maxw)
{
    int key = FIT_KEY(maxw * 2 + (fnt == F_LISTB));
    if (it->fit_w != key)
    {
        it->fit_w = key;
        it->fit_len = fit_len(it->name, fnt, maxw);
    }
    return fitted(it->name, it->fit_len);
}


/* a row's label as cut; the selected row's, cut and still (under the box
   whole, faded in whole), scrolls through instead */
static void row_text(const struct column *c, int k, const struct item *it,
                     const char *label, int x, int y, int maxw, int fnt, unsigned col,
                     bool still)
{
    if (!(still && it->fit_len >= 0 && k == c->sel && row_scrolls(c)
          && scr_text(SCR_ROW, (uintptr_t)it->name, x, y, maxw, it->name, fnt, col)))
        text(x, y, label, fnt, col);
}

/* a row is [lead] label (second line under it) ........ [trail]: the
   lead and the trail's pieces take their room, the label is cut to what
   is left. A piece is one of the shared ones or draws itself */
enum { RP_NONE, RP_SPACE, RP_TEXT, RP_SWITCH, RP_SLIDER, RP_CUSTOM };
struct row;
struct row_part {
    char kind;
    bool muted;             /* RP_TEXT: in the muted ink */
    short w, gap;           /* its room (RP_TEXT: measured), the gap left of it */
    int v;                  /* RP_SWITCH on, RP_SLIDER 0..256 */
    const char *s;          /* RP_TEXT; the second line's text */
    /* RP_CUSTOM: drawn in its room from x; y the row's top, or the second
       line's */
    void (*draw)(const struct row *r, const struct row_part *p, int x, int y);
    const void *arg;
};
#define ROW_TRAIL 2
struct row {
    const struct column *c;
    int k;
    struct item *it;
    int x0, xr, y, h;       /* the label's left at rest, the right end, the row */
    int cover, al;          /* under the box 0..256, faded in 0..256 */
    int fnt;                /* the label's */
    unsigned ink;           /* the label's, before the box turns it */
    bool two;               /* room for a second line */
    bool scrolls;           /* the selected label scrolls when cut */
    struct row_part lead;
    struct row_part sub;    /* RP_TEXT or RP_CUSTOM, under the label */
    bool sub_fit;           /* the second line's text is cut, kept in the item */
    bool sub_fresh;         /* made for this frame: measured anew */
    struct row_part trail[ROW_TRAIL];   /* from the right end */
    /* where the block (lead and label) of a width starts; NULL at x0 */
    int (*place)(const struct row *r, int w);
    const void *ctx;
    int ly;                 /* the label's top, w_row's */
    bool nolabel;           /* the label is on its way to the title */
};

static void row_part_draw(const struct row *r, const struct row_part *p, int x)
{
    switch (p->kind)
    {
    case RP_TEXT:
        text_right(x + p->w, r->ly, p->s, F_LIST,
                   row_ink(p->muted ? C_MUTED : C_FG, r->cover, r->al));
        break;
    case RP_SWITCH:
        draw_switch(x, r->y + (r->h - 14) / 2, p->v, r->cover > 128, r->al);
        break;
    case RP_SLIDER:
        w_slide(x, r->y + (r->h - 14) / 2, p->w, p->v, r->cover > 128, false, r->al);
        break;
    case RP_CUSTOM:
        p->draw(r, p, x, r->y);
        break;
    }
}

static void w_row(struct row *r)
{
    int tx[ROW_TRAIL], fx = r->xr;
    for (int i = 0; i < ROW_TRAIL && r->trail[i].kind != RP_NONE; i++)
    {
        struct row_part *p = &r->trail[i];
        if (p->kind == RP_TEXT)
            p->w = text_w(p->s, F_LIST);
        fx -= p->w;
        tx[i] = fx;
        fx -= p->gap;
    }
    int lw = r->lead.w, maxw = fx - r->x0 - lw;
    r->ly = r->two ? r->y + (r->h - lead(F_LIST) - font_h[F_ROW2]) / 2
                   : r->y + (r->h - font_h[F_LIST]) / 2;
    struct item *it = r->it;
    char lbuf[128];
    const char *label = row_fit(it, r->fnt, maxw);
    const char *sub = r->sub.kind == RP_TEXT ? r->sub.s : NULL;
    if (sub && r->sub_fit)
    {
        /* fitted() has one buffer, which the second line's takes next */
        if (label != it->name)
        {
            rb->strlcpy(lbuf, label, sizeof(lbuf));
            label = lbuf;
        }
        if (it->sfit_w != FIT_KEY(maxw) || r->sub_fresh)
        {
            it->sfit_w = FIT_KEY(maxw);
            it->sfit_len = fit_len(sub, F_ROW2, maxw);
        }
        sub = fitted(sub, it->sfit_len);
    }
    int bx = r->x0, sx = r->x0 + lw;
    if (r->place)
    {
        /* without a lead, each line is placed on its own */
        int tw = text_w(label, r->fnt), sw = sub ? text_w(sub, F_ROW2) : 0;
        bx = r->place(r, lw + (lw ? MAX(tw, sw) : tw));
        sx = lw ? bx + lw : sub ? r->place(r, sw) : bx;
    }
    unsigned fg = row_ink(r->ink, r->cover, r->al);
    if (r->nolabel)
        ;
    else if (r->scrolls)
        row_text(r->c, r->k, it, label, bx + lw, r->ly, maxw, r->fnt, fg,
                 r->cover == 256 && r->al == 256);
    else
        text(bx + lw, r->ly, label, r->fnt, fg);
    if (sub)
        text(sx, r->ly + lead(F_LIST), sub, F_ROW2, row_ink(C_MUTED, r->cover, r->al));
    else if (r->sub.kind == RP_CUSTOM)
        r->sub.draw(r, &r->sub, sx, r->ly + lead(F_LIST));
    for (int i = 0; i < ROW_TRAIL && r->trail[i].kind != RP_NONE; i++)
        row_part_draw(r, &r->trail[i], tx[i]);
    if (r->lead.kind == RP_CUSTOM)
        r->lead.draw(r, &r->lead, bx, r->y);
}

/* a colour setting's square: the accent's, ringed where it would sit on
   itself; a colorway's ground and accent, halves of one ringed square */
static void row_swatch(const struct row *r, const struct row_part *p, int x, int y)
{
    bool on = r->cover > 128;
    int al = r->al, sy = y + (r->h - 12) / 2;
    if (p->arg == &rb->global_settings->shell_accent)
    {
        fill(x, sy, 12, 12, mix(C_BG, on ? C_ONSEL : C_ACCENT, al));
        if (on)
            fill(x + 2, sy + 2, 8, 8, mix(C_BG, C_ACCENT, al));
    }
    else
    {
        fill(x, sy, 12, 12, mix(C_BG, on ? C_ONSEL : C_FG, al));
        fill(x + 1, sy + 1, 5, 10, C_BG);
        fill(x + 6, sy + 1, 5, 10, mix(C_BG, C_ACCENT, al));
    }
}

static void draw_panel_row(struct column *c, int k, int ox, int y, int w, int h,
                           int cover, int open, int al)
{
    const struct prow *p = &c->ps->rows[k];
    struct item *it = &c->ps->items[k];
    char buf[40];
    bool on = cover > 128;
    int lx = ox + TEXT_INSET + SEL_INDENT * open / 256;
    int xr = ox + w - 8;
    struct row r = {
        .c = c, .k = k, .it = it, .x0 = lx, .xr = xr, .y = y, .h = h,
        .cover = cover, .al = al, .fnt = on ? F_LISTB : F_LIST, .ink = C_FG,
        .two = row_tall(c, k), .sub_fit = true,
    };
    if (r.two)
        r.sub = (struct row_part){ .kind = RP_TEXT, .s = BIG_BATT_SUB };

    if (p->kind == P_HEADER)
    {
        int i = rb->strlcpy(buf, it->name, sizeof(buf));
        for (i = MIN(i, (int)sizeof(buf) - 1); i-- > 0;)
            if (buf[i] >= 'a' && buf[i] <= 'z')
                buf[i] -= 'a' - 'A';
        text(ox + TEXT_INSET, y + 8, buf, F_CAP, mix(C_BG, C_MUTED, al));
        return;
    }
    if (p->kind == P_ACTION)
    {
        /* Rebuild asks first; Update says how far its scan is */
        struct tagcache_stat *st = rb->tagcache_get_stat();
        const char *v = ">";
        if (p->off == ACT_UPDATE)
        {
            v = st->ready ? "" : "Not ready";
            if (st->updating)
            {
                rb->snprintf(buf, sizeof(buf), "%d files", st->processed_entries);
                v = buf;
            }
        }
        if (v[0])
            r.trail[0] = (struct row_part){ .kind = RP_TEXT, .gap = 8, .s = v,
                                            .muted = p->off == ACT_UPDATE };
        w_row(&r);
        return;
    }
    if (p->kind == P_INFO)
    {
        /* the value on the right; Storage opens a view of its own */
        struct row_part *t = r.trail;
        if (p->off == INFO_STORAGE)
            *t++ = (struct row_part){ .kind = RP_TEXT, .gap = 8, .s = ">" };
        *t = (struct row_part){ .kind = RP_TEXT, .muted = true, .gap = 8,
                                .s = info_value(p->off, buf, sizeof(buf)) };
        w_row(&r);
        return;
    }
    const struct settings_list *s = c->ps->set[k];
    bool slides = s && row_slides(p, s);
    const char *v = NULL;           /* the value, as the core words it */
    int count = 1, val = 0;
    if (s && !set_is(s, F_BOOL_SETTING))
    {
        v = rb->option_get_valuestring(s, buf, sizeof(buf), *(int *)s->setting);
        if (slides)
            rb->get_setting_info_for_bar(s, 0, &count, &val);
    }
    int fr = count > 1 ? val * 256 / (count - 1) : 0;
    if (k == c->sel && slides && edit_p > 128)
    {
        /* being set: the label small on top, the slider under it */
        unsigned fg = row_ink(C_FG, cover, al);
        text(lx, y + 3, it->name, F_CAP, fg);
        text_right(xr, y + 17, v, F_LIST, fg);
        w_slide(lx, y + 19, w - 72 - (lx - ox), fr, on, true, al);
        return;
    }
    /* the widget on the right, the value left of it */
    const struct user_settings *gs = rb->global_settings;
    struct row_part *t = r.trail;
    if (!s)
    {
        *t++ = (struct row_part){ .kind = RP_TEXT, .gap = 8, .s = ">" };
        /* the Equalizer's link says the preset it is on, Battery its level */
        if (p->kind == P_LINK && p->lang == LANG_EQUALIZER)
            *t = (struct row_part){ .kind = RP_TEXT, .muted = true, .gap = 8,
                                    .s = eq_name() };
        else if (p->kind == P_PANEL && p->off == PANEL_BATTERY)
            *t = (struct row_part){ .kind = RP_TEXT, .muted = true, .gap = 8,
                                    .s = info_value(INFO_BATTERY, buf, sizeof(buf)) };
    }
    else if (set_is(s, F_BOOL_SETTING))
        *t = (struct row_part){ .kind = RP_SWITCH, .w = 28, .gap = 8,
                                .v = *(bool *)s->setting };
    else if (slides)
    {
        *t++ = (struct row_part){ .kind = RP_SLIDER, .w = 72, .gap = 8, .v = fr };
        *t = (struct row_part){ .kind = RP_TEXT, .muted = true, .gap = 8, .s = v };
    }
    else
    {
        if (s->setting == &gs->shell_accent || s->setting == &gs->shell_affiche_cw
            || s->setting == &gs->shell_ludique_cw)
            *t++ = (struct row_part){ .kind = RP_CUSTOM, .w = 12, .gap = 6,
                                      .draw = row_swatch, .arg = s->setting };
        *t = (struct row_part){ .kind = RP_TEXT, .gap = 8, .s = v };
    }
    w_row(&r);
}

/* where row a's top sits in a given slot; ga, the gap row a ends on, is
   left out of the centring */
int slot_top(const struct slotpos *s, int above, int f, int ha, int hb, int ga)
{
    int centred = s->focus - (ha - ga) / 2 - f * (ha + hb + ga) / 2 / 256;
    int anchored = s->top + 4 + above;      /* row 0 top for a list at rest */
    int t = lerp(anchored, centred, s->anchor);
    return lerp(t, MIN(anchored, centred), s->fol);
}

/* the rows of a list that is coming in arrive in a staircase, top row
   first; a negative step runs it backwards, for a list on its way out */
int stagger_p(int st_ms, int st_step, int r)
{
    if (st_step == 0)
        return 256;
    int s = st_step < 0 ? -st_step : st_step;
    int p = ease(clampi((st_ms - MIN(r, 8) * s) * 256 / 160, 0, 256));
    return st_step < 0 ? 256 - p : p;
}

/* a label sits at the inset when its column is active and flushed right
   when it is passive; the position is resolved in each slot and the two
   results interpolated, because adding two rounded lerps lets the label
   turn back by a pixel as the column settles */
static int label_x(const struct slotpos *sa, const struct slotpos *sb,
                   int p, int indent, int tw)
{
    int la = sa->x + lerp(TEXT_INSET + indent, sa->w - TEXT_INSET - tw, sa->pas);
    int lb = sb->x + lerp(TEXT_INSET + indent, sb->w - TEXT_INSET - tw, sb->pas);
    return lerp(la, lb, p) - clip_x;
}

/* a thumbnail, its square held while it decodes */
static void draw_thumb(int x, int y, uint32_t key, uint32_t ukey, int32_t seek,
                       const char *file, int how, int alpha)
{
    struct cover cv;
    cover_get(key, ukey, seek, file, how, false, &cv);
    if (!cv.px || cv.fade < 256)
        fill(x, y, THUMB_S, THUMB_S, mix(C_BG, C_SURFACE, alpha));
    unsigned long t0 = NOW_US();
    if (cv.under)
        blit(cv.under, THUMB_S, x + clip_x, y + clip_y, THUMB_S, THUMB_S,
             alpha * cv.ufade / 256);
    if (cv.px)
        blit(cv.px, THUMB_S, x + clip_x, y + clip_y, THUMB_S, THUMB_S,
             alpha * cv.fade / 256);
    us_art += NOW_US() - t0;
}

/* a playlist's covers: the first track's on the second's, STACK_BX right
   and STACK_BY down. The front one casts a black shade, 1 px down and
   right; the back one its own shade, then a third cover's edge and that
   one's shade, both 1 px smaller. Those three are tones of whatever they
   lie on, the page or the selection: it, mixed with white or black to a
   set brightness, so its hue stays exactly its own. Only
   the right and bottom edge of each shows, so each tone reads the bare
   background. lines 0..256 fades shades and edge, which the covers shed
   as they fly apart to their rows */
enum { TN_SHADE, TN_EDGE, TN_FAR, TN_BLACK };

/* the tone t of colour c: c mixed with white to brighten it, or scaled
   towards black to darken it, until its luma reaches a line through the
   mock-up's values on white and the selection's on the device. A mix with
   white or black keeps the channels' ratios of differences, so the hue;
   saturation fades with the mix, as a tint's does */
static unsigned tone_of(unsigned c, int t)
{
    /* luma on white, and how much less per unit of c's luma below white
       (1/256) */
    static const short tl[3][2] = {
        { 47,  0 },             /* the back cover's shade */
        { 198, 121 },           /* a third cover's edge: dimmer than white,
                                   a step brighter than the selection */
        { 119, 79 },            /* its shade */
    };
    int r = RGB_UNPACK_RED(c), g = RGB_UNPACK_GREEN(c), b = RGB_UNPACK_BLUE(c);
    int y = (77 * r + 150 * g + 29 * b) >> 8;
    int yt = tl[t][0] - (255 - y) * tl[t][1] / 256;
    if (yt >= y)
    {
        int a = y < 255 ? (yt - y) * 256 / (255 - y) : 0;
        return LCD_RGBPACK(lerp(r, 255, a), lerp(g, 255, a), lerp(b, 255, a));
    }
    yt = MAX(yt, 0);
    return LCD_RGBPACK(r * yt / y, g * yt / y, b * yt / y);
}

/* a rectangle of the screen turned to tone t, at an opacity 0..256 */
static void fill_tone(int x, int y, int w, int h, int t, int alpha)
{
    unsigned a = alpha * 32 / 256;
    x += clip_x;
    y += clip_y;
    int x1 = MIN(x + w, bl_x1), y1 = MIN(y + h, bl_y1);
    x = MAX(x, bl_x0);
    y = MAX(y, bl_y0);
    if (!a || x >= x1 || y >= y1)
        return;
    for (int r = y; r < y1; r++)
    {
        fb_data *d = fb + r * fb_stride;
        for (int i = x; i < x1; i++)
            put_px(d + i, spread(tone_of(d[i], t)), a);
    }
}

/* the right and bottom edge of an n px square, what shows of it under
   the one above */
static void stack_edge(int x, int y, int n, int t, int alpha)
{
    if (t == TN_BLACK)
    {
        fill_a(x + n - 1, y, 1, n, LCD_BLACK, alpha);
        fill_a(x, y + n - 1, n - 1, 1, LCD_BLACK, alpha);
        return;
    }
    fill_tone(x + n - 1, y, 1, n, t, alpha);
    fill_tone(x, y + n - 1, n - 1, 1, t, alpha);
}

/* ukey: an episode's, key its own and ukey its show's */
void draw_stack_back(int x, int y, uint32_t key, uint32_t ukey, const char *file,
                     int lines, int alpha)
{
    int la = lines * alpha / 256;
    if (la)
    {
        stack_edge(x + 4, y + 4, THUMB_S - 1, TN_FAR, la);
        stack_edge(x + 3, y + 3, THUMB_S - 1, TN_EDGE, la);
        stack_edge(x + 1, y + 1, THUMB_S, TN_SHADE, la);
    }
    draw_thumb(x, y, key, ukey, 0, file, ukey ? AH_EPISODE : AH_SETTING, alpha);
}

void draw_stack_front(int x, int y, bool back, uint32_t key, uint32_t ukey,
                      const char *file, int lines, int alpha)
{
    int la = lines * alpha / 256;
    if (la && back)
        stack_edge(x + 1, y + 1, THUMB_S, TN_BLACK, la);
    draw_thumb(x, y, key, ukey, 0, file, ukey ? AH_EPISODE : AH_SETTING, alpha);
}

/* ---------- drawing: menu rows ---------- */
static const char *const pause_after_name[PAUSE_AFTER_NUM_MODES] = {
    "Off", "This Track", "This Album",
};

static int rating_now(void)
{
    struct mp3entry *id3 = playing_id3();
    return ui.rate_edit ? rate_v : id3 ? clampi(id3->rating, 0, 10) : 0;
}

/* the rating's stars, under Rating; being set, the unlit ones show the
   row's ground through */
static void row_stars(const struct row *r, const struct row_part *p, int x, int y)
{
    (void)p;
    unsigned off = mix(C_BG, mix(C_SEP, mix(C_SEL, C_ONSEL, 96), r->cover), r->al);
    draw_stars(x, y + (font_h[F_ROW2] - 10) / 2, rating_now(),
               row_ink(ui.rate_edit ? C_FG : C_MUTED, r->cover, r->al), off);
}

/* a label, cut with "..." to its room; two-line rows carry their value
   or the stars under it; Chapters opens a level */
static void draw_menu_row(struct column *c, int k, int x, int y, int w, int h,
                          int cover, int open, int a)
{
    struct item *it = &c->items[k];
    if (it->sort == MA_SEP)
    {
        fill(x, y + h / 2, w, 1, mix(C_BG, C_SEP, a));
        return;
    }
    struct row r = {
        .c = c, .k = k, .it = it, .x0 = x + TEXT_INSET + SEL_INDENT * open / 256,
        .xr = x + w - 8, .y = y, .h = h, .cover = cover, .al = a,
        .fnt = cover > 128 ? F_LISTB : F_LIST, .ink = C_FG,
        .two = row_tall(c, k), .scrolls = true,
    };
    if (it->sort == MA_CHAPTERS)
        r.trail[0] = (struct row_part){ .kind = RP_TEXT, .gap = 8, .s = ">" };
    if (it->sort == MA_PAUSE)
        r.sub = (struct row_part){ .kind = RP_TEXT,
                                   .s = pause_after_name[audio_get_pause_after()] };
    else if (it->sort == MA_RATING)
        r.sub = (struct row_part){ .kind = RP_CUSTOM, .draw = row_stars };
    w_row(&r);
}

/* Add Tracks: of the tracks row k holds, how many are checked */
static void at_scan(const struct column *c, int k, struct acnt *a)
{
    struct tagcache_search tcs;
    struct column t;
    char fn[MAX_PATH];
    rb->memset(&t, 0, sizeof(t));
    cat_filters(c, k, &t);
    a->n = a->tot = 0;
    a->gen = addt.gen;
    if (rb->tagcache_search(&tcs, tag_title))
    {
        add_filters(&tcs, &t);
        while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
        {
            if (!rb->tagcache_retrieve(&tcs, tcs.idx_id, tag_filename, fn, sizeof(fn))
                || a->tot == 0xffff)
                continue;
            a->tot++;
            a->n += at_find(fn) >= 0;
        }
        rb->tagcache_search_finish(&tcs);
    }
    addt.scan_us = NOW_US();
}

/* a row that can be checked: a playlist's track once Select began, and
   in Add Tracks a track, or a row that holds some: all of them checked,
   or part */
int row_check(const struct column *c, int k)
{
    const struct item *it = &c->items[k];
    if (c->kind == K_PLTRACKS)
        return psel.on && !psel.moving ? psel_has(k) : CK_NONE;
    if (!addt.on || rc_prev(c, k))
        return CK_NONE;
    if (c->kind == K_TRACKS)
        return it->file && at_find(it->file) >= 0;
    uint32_t id = at_cid(c, k);
    if (!id)
        return CK_NONE;
    struct acnt *a = at_cnt(id);
    if (a->gen != addt.gen)
    {
        /* one read a frame: the others keep the mark they had */
        if (NOW_US() - addt.scan_us < 15000)
            addt.stale = true;
        else
            at_scan(c, k, a);
    }
    return !a->n ? CK_OFF : a->n >= a->tot ? CK_ON : CK_PART;
}

/* its mark, at the row's end: a ring, a disc with a check, or with a
   dash; the box's ink under the box */
#define PICK_W 16
static void list_pick(const struct row *r, const struct row_part *p, int x, int y)
{
    int cy = y + r->h / 2, al = r->al;
    if (p->v == CK_OFF)
    {
        fill_r(x, cy - 8, PICK_W, PICK_W, 8,
               mix(mix(C_BG, C_MUTED, 150), mix(C_SEL, C_ONSEL, 170), r->cover), al);
        fill_r(x + 2, cy - 6, PICK_W - 4, PICK_W - 4, 6, mix(C_BG, C_SEL, r->cover), al);
        return;
    }
    unsigned disc = mix(C_ACCENT, C_ONSEL, r->cover), ink = mix(C_ONSEL, C_SEL, r->cover);
    fill_r(x, cy - 8, PICK_W, PICK_W, 8, disc, al);
    if (p->v == CK_ON)
        w_check(x + 2, cy, ink, al);
    else
        fill(x + 4, cy - 1, 8, 2, mix(disc, ink, al));
}

/* a list row's lead: its thumbnail, a playlist's stack, New Playlist's
   plus on an empty cover */
static void list_thumb(const struct row *r, const struct row_part *p, int x, int y)
{
    (void)p;
    const struct column *c = r->c;
    const struct item *it = r->it;
    int h = r->h, rp = r->al;
    if ((c->kind == K_PLAYLISTS && it->sort == PL_NEW)
        || (c->kind == K_PLTRACKS && it->sort == PT_ADD))
    {
        int ty = y + (h - THUMB_S) / 2;
        unsigned on = mix(C_BG, C_MUTED, rp);
        fill(x, ty, THUMB_S, THUMB_S, mix(C_BG, C_SURFACE, rp));
        fill(x + THUMB_S / 2 - 7, ty + THUMB_S / 2 - 1, 14, 2, on);
        fill(x + THUMB_S / 2 - 1, ty + THUMB_S / 2 - 7, 2, 14, on);
    }
    else if (c->kind == K_PLAYLISTS || rc_prev(c, r->k)
             || (c == lift.c && psel.moving && r->k == c->sel))    /* the tracks moved as one */
    {
        int ty = y + (h - THUMB_S - STACK_DH) / 2;
        if (it->file2)
            draw_stack_back(x + STACK_BX, ty + STACK_BY, it->key2, 0, it->file2, 256, rp);
        draw_stack_front(x, ty, it->file2, it->key, 0, it->file, 256, rp);
    }
    /* In Progress: the episodes heard last, each one's own on its show's */
    else if (ip_row(c, r->k))
    {
        int ty = y + (h - THUMB_S - STACK_DH) / 2;
        if (it->file2)
            draw_stack_back(x + STACK_BX, ty + STACK_BY, ep_key(it->file2), it->key2,
                            it->file2, 256, rp);
        draw_stack_front(x, ty, it->file2, ep_key(it->file), it->key, it->file, 256, rp);
    }
    /* episodes under way, and in Up next: each one's own, embedded first,
       on its show's */
    else if (c->kind == K_EPISODES || (c->kind == K_QUEUE && it->file && is_episode(it->file)))
        draw_thumb(x, y + (h - THUMB_S) / 2, ep_key(it->file), it->key, 0, it->file,
                   AH_EPISODE, rp);
    else
        draw_thumb(x, y + (h - THUMB_S) / 2, it->key, 0,
                   c->kind == K_BOOKS || c->kind == K_TRACKS ? 0 : it->seek, it->file,
                   c->kind == K_SHOWS || c->kind == K_BOOKS ? AH_SHOW : AH_SETTING, rp);
}

/* the language in use: a check, the box's ink under the box */
static void list_check(const struct row *r, const struct row_part *p, int x, int y)
{
    (void)p;
    w_check(x, y + r->h / 2, mix(C_ACCENT, C_ONSEL, r->cover), r->al);
}

/* a list row's trail: an episode's state, a dot when new, a ring filled
   with what was heard when under way; a book's or a chapter's, that same
   ring. Both are 10 px across, so a row's end keeps its shape whatever
   the state */
static void list_state(const struct row *r, const struct row_part *p, int x, int y)
{
    (void)p;
    const struct column *c = r->c;
    const struct item *it = r->it;
    /* the gap to the label is EP_W's slack, the indent p's extra width:
       the marker sits between them */
    int cx = x + EP_W - 5, cy = y + r->h / 2, rp = r->al;
    unsigned on = mix(C_ACCENT, C_ONSEL, r->cover);
    if (it->sort == EP_NEW)
        w_dot(cx, cy, EP_DOT, on, rp);
    else
    {
        /* a book: heard of its length, which is in at */
        int32_t done = c->kind == K_BOOKS ? it->at - it->len : it->at;
        int32_t all = c->kind == K_BOOKS ? it->at : it->len;
        w_ring(cx, cy, EP_RING, EP_STROKE, done, all, on, EP_TRACK, rp);
    }
}

/* where a list's block sits: at the inset when the column is active,
   flushed right when passive */
struct list_place { const struct slotpos *sa, *sb; int p, indent, dx; };
static int list_place(const struct row *r, int w)
{
    const struct list_place *lp = r->ctx;
    return label_x(lp->sa, lp->sb, lp->p, lp->indent, w) + lp->dx;
}

/* st_step 0: no staircase, the rows fade in place by alpha */
void draw_column(struct column *c, const struct slotpos *sa,
                 const struct slotpos *sb, int p, int act, int alpha,
                 int st_ms, int st_step)
{
    int sx = lerp(sa->x, sb->x, p), w = lerp(sa->w, sb->w, p);
    int stop = lerp(sa->top, sb->top, p), spas = lerp(sa->pas, sb->pas, p);
    if (sx >= LCD_WIDTH || sx + w <= 0 || c->count == 0)
        return;
    use_clip(0, stop, LCD_WIDTH, LCD_HEIGHT - stop);
    int ox = sx - clip_x;

    /* row tops around the animated position: the vertical position is
       resolved in each slot and the two results interpolated, so the list
       travels in a straight line instead of following a mix of anchors */
    int a = clampi(c->pos >> 8, 0, c->count - 1);
    int f = c->pos & 255;
    int ha = row_h(c, a);
    int hb = a + 1 < c->count ? row_h(c, a + 1) : ha;
    int above = 0;
    for (int i = 0; i < a; i++)
        above += row_h(c, i);
    int ga = pq_gap(c, a);
    int top_a = lerp(slot_top(sa, above, f, ha, hb, ga),
                     slot_top(sb, above, f, ha, hb, ga), p) - clip_y;

    /* walk up to the first visible row */
    int k = a, y = top_a;
    while (k > 0 && y > -ROW2_SEL_H)
    {
        k--;
        y -= row_h(c, k);
    }
    bool cut = y < 0;           /* a row runs up past the cut edge */

    /* the selection box slides from row to row, one row high: the height
       of the rows it is between */
    int bh = lerp(row_sel_k(c, a), row_sel_k(c, MIN(a + 1, c->count - 1)), f);
    if (a == c->sel && panel_slider(c, a) && edit_p)
        bh = row_h(c, a);
    int by = row_is_header(c, a) ? top_a + ha : top_a + f * ha / 256;
    /* rows arrive from a short offset but leave for good: they travel to
       the right edge, clearing the slot the column behind slides into */
    int dist = !st_step ? 0 : st_step < 0 ? LCD_WIDTH - ox : 72;
    int bp = st_step ? stagger_p(st_ms, st_step, a - k) : alpha;
    if (bp)
        fill_r(ox + dist * (256 - bp) / 256, by, w, bh, met->radius,
               mix(C_BG, mix(C_PASSIVE, C_SEL, act), bp), 256);

    for (int r = 0; k < c->count && y < LCD_HEIGHT - clip_y; y += row_h(c, k), k++, r++)
    {
        int gap = pq_gap(c, k);
        int h = row_h(c, k) - gap;
        int raw = row_cover(c, k);
        int cover = raw * act / 256;
        int open = row_open(c, k);
        int rp = st_step ? stagger_p(st_ms, st_step, r) : alpha;
        int rx = ox + dist * (256 - rp) / 256;
        if (!rp)
            continue;
        if (gap)
            fill(rx + 8, y + h + gap / 2, w - 16, 1, mix(C_BG, C_SEP, rp));

        if (c->kind == K_PANEL)
        {
            draw_panel_row(c, k, rx, y, w, h, cover, open, rp);
            continue;
        }
        if (c->kind == K_MENU)
        {
            draw_menu_row(c, k, rx, y, w, h, cover, open, rp);
            continue;
        }

        /* label: left with the selection's indent when active, flushed
           right and muted when passive, bold where the box is, cut with
           "..." when too long; the second line in small muted type */
        struct item *it = &c->items[k];
        if (!it->name)
        {
            if (c->review)
                review_fill(c, k);
            else
                queue_fill(c, k);
        }
        unsigned ink = mix(C_FG, C_MUTED, spas * (256 - raw) / 256);
        int fnt = raw > 128 ? F_LISTB : F_LIST;
        /* the indent belongs to the active end of the blend below; scaling
           it by the blend too makes the label drift right while the column
           still slides left, a visible hitch on its last pixels */
        int indent = SEL_INDENT * open / 256;
        /* an album's thumbnail leads its label: the two move as one block */
        int th = lead_w(c);
        /* an episode's state closes its row: a dot when new, a ring under
           way; a book's or a chapter's, a ring under way. It keeps the
           label's inset on its own side, the selection's indent included,
           so both margins stay equal as the row slides */
        int ew = c->kind == K_EPISODES || c->kind == K_BOOKS || c->kind == K_CHAPTERS
                 ? EP_W + indent : 0;
        /* the category's label is on its way to the title; In Progress's
           alone, its stack and its count go with the list */
        bool morphing = sets_morph && c == &cols[0] && k == c->sel;
        if (morphing && ui.section == H_SETTINGS)
            continue;
        struct list_place lp = { sa, sb, p, indent, rx - ox };
        struct row r = {
            .c = c, .k = k, .it = it, .x0 = rx + TEXT_INSET + indent,
            .xr = rx + w - TEXT_INSET, .y = y, .h = h, .cover = cover, .al = rp,
            .fnt = fnt, .ink = ink, .two = c->two, .scrolls = true,
            .place = list_place, .ctx = &lp, .nolabel = morphing,
        };
        /* covers on their way between a playlist's stack and its rows are
           drawn by the flight */
        bool flying = ((c->kind == K_PLAYLISTS || ip_row(c, k)) && stack_pair && k == c->sel)
                      || ((c->kind == K_PLTRACKS || ip_list(c)) && k < 2
                          && (stack_pair >> k & 1))
                      || (ui.art_fly && c == &cols[depth] && k == c->sel);
        if (th)
            r.lead = (struct row_part){ .kind = flying ? RP_SPACE : RP_CUSTOM, .w = th,
                                        .draw = list_thumb };
        /* passive, the labels flush right run where the state is */
        if (ew)
            r.trail[0] = (struct row_part){
                .kind = spas < 128 && (it->sort == EP_PROG
                                       || (it->sort == EP_NEW && c->kind == K_EPISODES))
                        ? RP_CUSTOM : RP_SPACE,
                .w = ew, .draw = list_state };
        /* the language in use, checked */
        if (c->kind == K_LANGS && !rb->strcmp(it->file, rb->global_settings->lang_file))
            r.trail[0] = (struct row_part){ .kind = RP_CUSTOM, .w = CHECK_W,
                                            .draw = list_check };
        int ck = row_check(c, k);
        if (ck != CK_NONE)
            r.trail[0] = (struct row_part){ .kind = spas < 128 ? RP_CUSTOM : RP_SPACE,
                                            .w = PICK_W, .gap = 8, .v = ck,
                                            .draw = list_pick };
        char sbuf[96];
        const char *sub = c->two ? row_sub(c, it, sbuf, sizeof(sbuf)) : NULL;
        if (sub)
        {
            /* made now: measured now */
            r.sub = (struct row_part){ .kind = RP_TEXT, .s = sub };
            r.sub_fit = true;
            r.sub_fresh = sub == sbuf;
        }
        w_row(&r);
        /* the row being moved, in Up next or the playlists: up and down
           marks on its end */
        if (k == c->sel && c == lift.c)
        {
            unsigned m = row_ink(C_FG, cover, rp);
            int mx = rx + w - TEXT_INSET - 8, cy = y + h / 2;
            for (int i = 0; i < 5; i++)
            {
                fill(mx - i, cy - 9 + i, 2, 2, m);
                fill(mx + i, cy - 9 + i, 2, 2, m);
                fill(mx - i, cy + 8 - i, 2, 2, m);
                fill(mx + i, cy + 8 - i, 2, 2, m);
            }
        }
    }
    use_full();
    /* soft edge where the list is cut */
    if (cut)
        fade_band(sx, sx + w, stop, FADE_H, FADE_SOLID);
}


/* ---------- scrolling text ---------- */

/* the focused list at rest, nothing over it */
bool row_scrolls(const struct column *c)
{
    if (!rb->global_settings->shell_scroll || ui.tk_on || ui.view || vol_shown || ui.qs_open
        || lift.c || ui.editing || col_moving(c))
        return false;
    if (ui.np_open)
        return ui.qm_open ? c == &qmcol : ui.q_open && c == &qcol;
    return ui.home_on ? c == &hcol : c == &cols[depth];
}
