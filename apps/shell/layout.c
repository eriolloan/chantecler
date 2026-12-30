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

/* Where everything sits: home's menu and panel, what each level of the
   scene shows, the header blocks under the title, and the geometry of
   the columns. Arithmetic over the columns and the theme's metrics --
   nothing here draws. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/home.h"
#include "shell/addtracks.h"
#include "shell/layout.h"
#include "shell/art.h"
#include "shell/widgets.h"

/* ---------- home layout ---------- */
int home_top(void)
{
    int total = ROW_H * (hcol.count - 1) + HROW_SEL_H;
    return SB_H + (LCD_HEIGHT - SB_H - total) / 2;
}

/* the bell: how far in a label sits, by its distance from the selection
   (1/256 rows); returns 1/256 px */
int home_indent(int d)
{
    static const unsigned char bell[4] = { 12, 10, 6, 2 };
    if (!HOME_BELL)
        return 0;
    if (d < 0)
        d = -d;
    int i = d >> 8;
    if (i >= 3)
        return bell[3] * 256;
    return bell[i] * 256 + (bell[i + 1] - bell[i]) * (d & 255);
}

/* where the selected label rests: what a section's title grows from */
void home_label_at(int k, int *x, int *y)
{
    *x = HOME_LX + home_indent(0) / 256;
    *y = home_top() + k * ROW_H + (HROW_SEL_H - font_h[F_HOME]) / 2;
}

/* ---------- what each level shows ---------- */
/* from level 2 on, one full-width list: an artist's albums, an album's or a
   genre's tracks; a settings panel, a show's episodes and an empty page
   take the screen from level 1 */
/* Add Tracks' exit menu, on MENU over the library's root: the level it
   opens on keeps the picker's own header and title, and the root stays
   off the screen, so only the menu moves */
bool at_exit(int d)
{
    return addt_on() && d == 1 && cols[0].kind == K_ROOT && cols[1].kind == K_MENU;
}

bool wide_at(int d)
{
    if (cols[d].kind == K_MENU)
        return false;
    return d >= 2 || (d == 1 && (cols[1].kind == K_PANEL || cols[1].kind == K_EPISODES
                                 || cols[1].kind == K_PLTRACKS || cols[1].kind == K_SOON
                                 || cols[1].kind == K_CHAPTERS));
}
/* level 1 named in the title, after its section's name: a settings
   category, Podcasts' In Progress */
bool subtitled(void)
{
    return ui.section == H_SETTINGS || (ui.section == H_PODCASTS && ip_list(&cols[1]));
}
/* the title stays on: always beside columns; over a settings panel and
   In Progress too, where their name follows the section's */
bool titled(int d)
{
    if (cols[d].kind == K_MENU)
        return at_exit(d);  /* the row it is for heads it, the picker's own does */
    return !wide_at(d) || (d == 1 && subtitled());
}
bool sets_morph;     /* this frame a category's label is the title's */
/* this frame the stack's covers fly, bit k the one of row k */
int stack_pair;
/* the cover shows with an artist's albums, with an album's tracks, with
   a show's episodes and with a book's chapters */
bool art_at(int d)
{
    return (d >= 2 && (cols[d].kind == K_ALBUMS
                       || (cols[d].kind == K_TRACKS && cols[d].filt_tag[0] == tag_album)))
           || (d >= 1 && ((cols[d].kind == K_EPISODES && cols[d].show)
                          || cols[d].kind == K_CHAPTERS));
}
/* Add Tracks' two-pane level: one full-width header line under the
   title, both panes kept below. The left texts and the rows can never
   meet. */
bool at_pane(int d)
{
    return addt_on() && d == 1 && cols[0].kind == K_ROOT && !wide_at(1)
           && cols[1].kind != K_MENU;
}

/* ---------- header blocks ---------- */
/* under the title on levels 0-1; deeper the title is gone and the name
   heads the screen in the headline font */
static int hdr_y(int d) { return titled(d) ? HDR_Y : HDR_Y2; }
static bool root_pair(int d);
static int root_lab_w(void);
/* the longest word of a text: no block of it can be narrower */
static int word_w(const char *s, int f)
{
    char w[64];
    int best = 0;
    while (*s)
    {
        const char *e = s;
        while (*e && *e != ' ')
            e++;
        int n = MIN((int)(e - s), (int)sizeof(w) - 1);
        memcpy(w, s, n);
        w[n] = '\0';
        best = MAX(best, text_w(w, f));
        s = *e ? e + 1 : e;
    }
    return best;
}
int hdr_w(int d)
{
    if (d == 0 || at_pane(d) || at_exit(d))
        return LCD_WIDTH - 2 * HOME_X;
    if (art_at(d))
        return ART2_X - HOME_X - 8;
    if (root_pair(d))
        return root_lab_w();    /* beside the root: as narrow as its labels */
    return wide_at(d) || cols[d].kind == K_MENU ? LCD_WIDTH - 2 * HOME_X
                                                : ACTIVE_X - HOME_X - 12;
}
int lead(int f) { return font_h[f] - LEAD_CUT; }    /* line step inside a block */

#define THUMB_GAP   8       /* a thumbnail to its label */
#define STACK_DW    6       /* a stack of two is that much wider */
int lead_w(const struct column *c)
{
    int th = thumbs_in(c) ? THUMB_S + THUMB_GAP : 0;
    if (c->kind == K_PLAYLISTS || c->recent || ip_row(c, 0))
        th += STACK_DW;
    return th;
}
/* Add Tracks' levels from 2 on: the count at the top, the name under it,
   its last line on the list, room kept for two and a detail line */
bool addt_deep(int d) { return hdrs[d].apart && wide_at(d); }
static int addt_top(void)
{
    return MAX(ART2_Y + ART2_H + 4,
               HDR_Y2 + font_h[F_SUB] + 8 + 2 * lead(F_HEAD) + font_h[F_SUB] + 8);
}
/* the name and its detail, the count aside */
static int name_h(const struct header *h)
{
    int y = h->lines * lead(h->font);
    if (h->sub[0])
        return y + font_h[F_SUB];
    return h->lines ? y - lead(h->font) + font_h[h->font] : 0;
}
static int hdr_bottom(int d)
{
    const struct header *h = &hdrs[d];
    if (!h->lines && !h->count[0])
        return TITLE_Y + font_h[F_TITLE];
    int y = hdr_y(d) + h->lines * lead(h->font);
    if (h->sub[0])
        y += lead(F_SUB);
    return y + font_h[F_SUB];
}
int hdr_top(int d)
{
    return addt_deep(d) ? addt_top() - 8 - name_h(&hdrs[d]) : hdr_y(d);
}
int count_y(int d)
{
    return addt_deep(d) ? HDR_Y2 : hdr_bottom(d) - font_h[F_SUB];
}

void set_header(int d, const char *ctx, const char *sub, const char *count)
{
    struct header *h = &hdrs[d];
    h->font = titled(d) ? F_LIST : F_HEAD;
    int hw = hdr_w(d);
    /* beside the root the block is as narrow as the labels and the count
       under it need. Its context line keeps its line while it is no
       wider than the labels' own box, and is broken at a space past
       that; a word wider still widens the block, never cut */
    if (root_pair(d))
    {
        int keep = root_lab_w() + SEL_INDENT + 2 * TEXT_INSET;
        hw = MAX(hw, text_w(count, F_SUB));
        hw = MAX(hw, MAX(word_w(ctx, h->font), word_w(sub, F_SUB)));
        if (text_w(ctx, h->font) <= MAX(hw, keep))
            hw = MAX(hw, text_w(ctx, h->font));
    }
    wrap2(ctx, h->font, hw, h->ctx, &h->lines, NULL);
    strlcpy(h->sub, fitted(sub, fit_len(sub, F_SUB, hw)), sizeof(h->sub));
    strlcpy(h->count, count, sizeof(h->count));
    h->busy = h->hot = h->apart = false;
}

/* ---------- layout per level ---------- */
/* Music's root beside a list: two columns, the root's labels flushed
   right against the screen's left edge */
static bool root_pair(int d)
{
    return d == 1 && cols[0].kind == K_ROOT && !wide_at(1) && !at_exit(1);
}

/* the width the root's labels need, bold as the selected row draws them */
static int root_lab_w(void)
{
    const struct column *c = &cols[0];
    int w = 0;
    for (int k = 0; k < c->count; k++)
        if (c->items[k].name)
            w = MAX(w, text_w(c->items[k].name, F_LISTB));
    return w;
}

/* what the header block above the root takes, its lines already broken
   to hdr_w(): where it is full width, under the title, nothing */
static int hdr_nat(int d)
{
    const struct header *h = &hdrs[d];
    if (at_pane(d))
        return 0;
    int w = 0;
    for (int l = 0; l < h->lines; l++)
        w = MAX(w, text_w(h->ctx[l], h->font));
    if (h->sub[0])
        w = MAX(w, text_w(h->sub, F_SUB));
    if (h->count[0])
        w = MAX(w, text_w(h->count, F_SUB) + (h->busy ? 8 + HDR_BAR_W : 0));
    return w;
}

/* the left column of a two-column level: the widest of its labels and of
   the header block over them, the block's left edge where the title's is;
   its labels are flushed right against its own edge */
static int root_w(int d)
{
    return HOME_X + MAX(root_lab_w(), hdr_nat(d)) + TEXT_INSET;
}

/* where the active list starts: against the left column, which the
   header no longer reaches past */
static int act_x(int d)
{
    return root_pair(d) ? root_w(d) + 16 : ACTIVE_X;
}


/* a passive list's selection lands on the active list's row grid */
static int grid_focus(int top, int selh)
{
    int f = FOCUS_Y;
    while (f - ROW_H - selh / 2 >= top)
        f -= ROW_H;
    while (f - selh / 2 < top)
        f += ROW_H;
    return f;
}

static int list_top(int d)
{
    if (addt_deep(d))
        return addt_top();
    return MAX(hdr_bottom(d) + 8, art_at(d) ? ART2_Y + ART2_H + 4 : 0);
}

/* the root rests at its top, its selection moving down it, and it keeps
   that place once it is passive: so the two-list level hangs on its
   grid, the list beside it taking the root's first row as its focus
   line, and nothing slides vertically as the level opens */
static int root_top(int d) { return hdr_bottom(d) + 4; }
static int root_focus(int d) { return root_top(d) + 4 + row_sel(&cols[0]) / 2; }

struct slotpos slot(int i, int d)
{
    struct slotpos s;
    int ptop = hdr_bottom(d) + 6;
    s.w = i == 0 ? ROOT_W : COL_W;
    s.top = SB_H;
    s.focus = FOCUS_Y;
    s.anchor = 256;             /* selection centred on the focus line */
    s.fol = 0;
    s.pas = i < d ? 256 : 0;    /* passive: labels flushed right */
    if (i < d)
    {
        s.top = ptop;
        s.focus = grid_focus(ptop, row_sel(&cols[i]));
        if (root_pair(d) && i == 0)
        {
            /* as wide as its words, against the screen's left edge */
            s.w = root_w(d);
            s.x = 0;
            s.top = root_top(d);
            s.anchor = 0;
        }
    }
    if (d == 0)
    {
        s.x = i == 0 ? HOME_X : LCD_WIDTH + 8;
        if (i == 0)
            s.top = root_top(0);
        if (i == 0 && (cols[0].kind == K_SHOWS || cols[0].kind == K_PLAYLISTS
                       || cols[0].kind == K_BOOKS))
        {
            /* the shows, the playlists, the books: wide, scrolling once
               the selection is down */
            s.x = LIST_L;
            s.w = LIST_R - s.x;
            s.focus = WIDE_FOCUS;
            s.fol = 256;
        }
        else if (i == 0)
            s.anchor = 0;       /* the root stays put, its selection moves */
        return s;
    }
    if (wide_at(d))
    {
        /* one list, full width under the header and the cover */
        if (i == d)
        {
            s.x = LIST_L;
            s.w = LIST_R - s.x;
            s.top = list_top(d);
            s.focus = WIDE_FOCUS;
            s.fol = 256;
        }
        else
            s.x = -(COL_W + 16) - COL_STEP * (d - 1 - i);
        return s;
    }
    if (i == d)
    {
        s.x = act_x(d);
        s.w = LIST_R - s.x;     /* the room the root freed, up to the margin */
        if (root_pair(d))
            s.focus = root_focus(d);
        if (cols[d].kind == K_MENU || at_pane(d))
            s.top = ptop;   /* its rows pass under the header, not over it */
    }
    else if (i < d && !(root_pair(d) && i == 0))
        s.x = at_exit(d) ? -(COL_W + 16) - COL_STEP * (d - 1 - i)
                         : PASSIVE_X - COL_STEP * (d - 1 - i);
    else if (i > d)
        s.x = LCD_WIDTH + 8;
    return s;
}

void art_rect(int d, int *x, int *y, int *w, int *h)
{
    *x = art_at(d) ? ART2_X : LCD_WIDTH;
    *y = ART2_Y;
    *w = LCD_WIDTH - ART2_X;
    *h = ART2_H;
}

static struct epart ep_arts[2];
static int ep_art_last;

const struct epart *ep_art_of(uint32_t key)
{
    for (int i = 0; i < 2; i++)
        if (ep_arts[i].key == key)
            return &ep_arts[i];
    return NULL;
}

/* the album the browser's cover shows at level d: the one selected among
   an artist's albums, or the one whose tracks are listed; for a show's
   episodes, the selected one's (seek -4) standing on the show's (ukey),
   else the show's (seek -3), as a book's is for its chapters */
void art_of_level(int d, uint32_t *key, int32_t *seek, uint32_t *ukey)
{
    const struct column *c = cols[d].kind == K_ALBUMS ? &cols[d] : &cols[d - 1];
    *key = 0;
    *seek = 0;
    *ukey = 0;
    if (cols[d].kind == K_CHAPTERS)
    {
        *key = cols[d].show;
        *seek = -3;
    }
    else if (cols[d].kind == K_EPISODES)
    {
        const struct column *e = &cols[d];
        *key = e->show;
        *seek = -3;
        const char *f = e->show && e->count > 0 ? e->items[e->sel].file : NULL;
        if (!f)
            return;
        *key = ep_key(f);
        *seek = -4;
        *ukey = e->show;
        if (!ep_art_of(*key))
        {
            ep_art_last ^= 1;
            struct epart *a = &ep_arts[ep_art_last];
            a->key = *key;
            strlcpy(a->path, f, sizeof(a->path));
        }
    }
    else if (c->count > 0 && c->kind == K_ALBUMS)
    {
        *key = c->items[c->sel].key;
        *seek = c->items[c->sel].seek;
    }
}


int sb_width(int d) { return art_at(d) ? ART2_X : LCD_WIDTH; }
/* off the screen, a long one too: "Podcasts In Progress" under a menu */
int title_x(int d)
{
    if (d == 0 || at_pane(d) || at_exit(d))
        return HOME_X;
    if (titled(d))
        return HOME_X - TITLE_STEP;
    const char *pre, *name;
    title_of(d, &pre, &name);
    return MIN(-240, -(text_w(pre, F_TITLE) + text_w(name, F_TITLE)));
}
