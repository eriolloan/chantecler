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

/* The home screen as it is drawn: its menu of sections, and the panel
   beside it -- the album grid for Music, a show or a book with its
   progress, the help a section shows while it is empty. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/art.h"
#include "shell/chrome.h"
#include "shell/grid.h"
#include "shell/home.h"
#include "shell/toast_art.h"
#include "shell/layout.h"
#include "shell/loaders.h"
#include "shell/rows.h"
#include "shell/widgets.h"

/* ---------- drawing: home ---------- */
bool title_morph;    /* this frame the selected label is the title's */

/* the menu, dx off its place; a staircase brings the rows in or takes them
   out to the left. With HOME_BELL, each label sits in by the bell of its
   distance from the selection. A label grows from the list's type to home's bold as the
   selection reaches it: between the two, both are drawn at one height. */
void draw_home(int dx, int alpha, int st_ms, int st_step)
{
    int fl = font_h[F_LIST], fh = font_h[F_HOME];
    int y = home_top();
    for (int k = 0; k < hcol.count; k++)
    {
        int cov = row_cover(&hcol, k);
        int h = ROW_H + (HROW_SEL_H - ROW_H) * cov / 256;
        int sp = stagger_p(st_ms, st_step, k);
        int a = sp * alpha / 256;
        if (a && !(title_morph && k == hcol.sel))
        {
            const char *s = home_items[k].name;
            int x8 = (HOME_LX + dx) * 256 + home_indent(k * 256 - hcol.pos) - 40 * (256 - sp);
            int th8 = fl * 256 + (fh - fl) * cov;       /* the label's height */
            int y8 = y * 256 + (h * 256 - th8) / 2;
            /* at an opacity: closing Now Playing, the labels come back
               over its cover */
            if (cov == 0 || cov == 256)
                text_a((x8 + 128) >> 8, (y8 + 128) >> 8, s, cov ? F_HOME : F_LIST,
                       C_FG, a);
            else
                text_morph(s, F_LIST, F_HOME, x8, y8, cov, cov, C_FG, a);
        }
        y += h;
    }
}

void fmt_count(char *buf, size_t n, int v, const char *noun)
{
    const char *pl = v == 1 ? "" : "s";
    if (v >= 1000)
        rb->snprintf(buf, n, "%d,%03d %s%s", v / 1000, v % 1000, noun, pl);
    else
        rb->snprintf(buf, n, "%d %s%s", v, noun, pl);
}

/* the podcast and book panels' text, centred under the cover: a line
   cut to w, and the title over up to n lines, the last one cut */
#define HP_META_GAP 4   /* the time left, set a little apart */
static int hp_line(int x, int y, int w, const char *s, int f, unsigned c, int a)
{
    const char *t = fitted(s, fit_len(s, f, w));
    text_a(x + (w - text_w(t, f)) / 2, y, t, f, c, a);
    return y + lead(f);
}

static int hp_title(int x, int y, int w, const char *s, int n, int a)
{
    char tmp[64];
    rb->strlcpy(tmp, s, sizeof(tmp));
    char *p = tmp;
    for (int k = 1; *p && k < n && text_w(p, F_LISTB) > w; k++)
    {
        int cut = -1;
        for (int i = 0; p[i]; i++)
        {
            if (p[i] != ' ')
                continue;
            p[i] = '\0';
            bool fits = text_w(p, F_LISTB) <= w;
            p[i] = ' ';
            if (!fits)
                break;
            cut = i;
        }
        if (cut < 0)
            break;      /* one long word: cut it here */
        p[cut] = '\0';
        y = hp_line(x, y, w, p, F_LISTB, C_FG, a);
        p += cut + 1;
    }
    return *p ? hp_line(x, y, w, p, F_LISTB, C_FG, a) : y;
}

/* the podcast heard last: its cover, its episode under way, and how many
   episodes are waiting overall. The panels' contents draw at their
   opacity over what is under them: two crossing in a move blend, where
   inks mixed towards the surface would stamp one over the other. */
static void draw_pod(int x0, int dy, int a)
{
    char buf[32];
    int x = x0 + 24, y = 20 + dy, s = 112, w = 112;
    int fade = 256;
    bool none;
    const fb_data *px = art_get(pod.key, 0, pod.path, AH_SHOW, true, &fade, &none);
    if (!px || fade < 256)
        fill_a(x, y, s, s, C_SEP, a);
    if (px)
        blit_cover(px, ART_S, pod.key, x * 256, y * 256, s * 256, s * 256, a * fade / 256);
    else if (none)
        draw_note(x, y, s, s, C_MUTED, a);
    y += s + 10;
    y = hp_title(x, y, w, pod.show, 2, a);
    if (pod.in_prog)
    {
        y = hp_line(x, y, w, pod.ep, F_SUB, C_FG, a) + HP_META_GAP;
        /* the one playing counts down */
        struct mp3entry *cur = playing_id3();
        int left = pod.left_min;
        if (cur && !rb->strcasecmp(db_rel(cur->path), db_rel(pod.path)))
            left = (int)((MAX(0, (long)cur->length - (long)cur->elapsed) + 59999) / 60000);
        rb->snprintf(buf, sizeof(buf), "%d min left", left);
        hp_line(x, y, w, buf, F_SUB, C_MUTED, a);
    }
    if (db_updating)
        rb->strlcpy(buf, "Updating library", sizeof(buf));
    else
        rb->snprintf(buf, sizeof(buf), "%d unplayed", pod.unread);
    if (pod.unread || db_updating)  /* centred in the panel, under the cover */
        text_a(x + (w - text_w(buf, F_CAP)) / 2, LCD_HEIGHT - 8 - font_h[F_CAP] + dy,
               buf, F_CAP, C_MUTED, a);
}

/* the book heard last: its cover, title, author and time left */
static void draw_book(int x0, int dy, int a)
{
    char buf[32], d[24];
    int x = x0 + 24, y = 20 + dy, s = 112, w = 112;
    if (bk.path[0])
    {
        int fade = 256;
        bool none;
        const fb_data *px = art_get(bk.key, 0, bk.path, AH_SHOW, true, &fade, &none);
        if (!px || fade < 256)
            fill_a(x, y, s, s, C_SEP, a);
        if (px)
            blit_cover(px, ART_S, bk.key, x * 256, y * 256, s * 256, s * 256, a * fade / 256);
        else if (none)
            draw_note(x, y, s, s, C_MUTED, a);
        y += s + 10;
        y = hp_title(x, y, w, bk.title, 3, a) + HP_META_GAP;
        /* the file playing counts down */
        struct mp3entry *cur = playing_id3();
        long left = bk.left_other + bk.left_file;
        if (cur && is_book_file(cur->path) && !rb->strcasecmp(db_rel(cur->path), db_rel(bk.path)))
            left = bk.left_other + MAX(0, (long)cur->length - (long)cur->elapsed);
        dur_str(d, sizeof(d), left);
        /* a stand-in was never started: its whole length, no countdown */
        if (left <= 0)
            rb->strlcpy(buf, "Finished", sizeof(buf));
        else
            rb->snprintf(buf, sizeof(buf), bk.heard ? "%s left" : "%s", d);
        hp_line(x, y, w, buf, F_SUB, C_MUTED, a);
    }
    if (db_updating)
        rb->strlcpy(buf, "Updating library", sizeof(buf));
    else
        fmt_count(buf, sizeof(buf), bk.count, "book");
    text_a(x + (w - text_w(buf, F_CAP)) / 2, LCD_HEIGHT - 8 - font_h[F_CAP] + dy,
           buf, F_CAP, C_MUTED, a);
}


/* a panel with nothing to show, once a walk or the boot file says so:
   its illustration at a quarter strength, then where the files go, all
   centred on the panel; lines are placed by their middles, from the
   illustration's top as in the mock-up */
static void draw_empty_help(int x0, int dy, int a, const unsigned char *art,
                            const char *title, const char *how,
                            const char *folder)
{
    int cx = x0 + (LCD_WIDTH - HPANEL_X) / 2, y = 26 + dy;
    paint_mask(cx - ART_PANEL_W / 2, y, ART_PANEL_W, ART_PANEL_H, art,
               C_FG, a / 4);
    /* a scan may yet find some: say so rather than how to add them */
    char seen[24];
    if (db_updating)
    {
        title = "Updating Library";
        rb->snprintf(seen, sizeof(seen), "%d files checked", db_checked);
        how = seen;
        folder = NULL;
    }
    text_a(cx - text_w(title, F_LISTB) / 2, y + 120 - font_h[F_LISTB] / 2,
           title, F_LISTB, C_MUTED, a);
    text_a(cx - text_w(how, F_SUB) / 2, y + 161 - font_h[F_SUB] / 2,
           how, F_SUB, C_MUTED, a);
    if (!folder)
        return;
    /* the folder's mark, a gap, its name: the pair centred */
    int fw = text_w(folder, F_SUB), gap = 4;
    int fx = cx - (ART_FOLDER_W + gap + fw) / 2, my = y + 179;
    paint_mask(fx, my - ART_FOLDER_H / 2, ART_FOLDER_W, ART_FOLDER_H,
               art_folder, C_MUTED, a);
    text_a(fx + ART_FOLDER_W + gap, my - font_h[F_SUB] / 2, folder, F_SUB,
           C_MUTED, a);
}

/* what entry e shows on the panel; Now Playing's cover is a node of its own */
static void draw_hcontent(int e, int x0, int dy, int a)
{
    char buf[32];
    int y = 54 + dy;
    switch (e)
    {
        case H_MUSIC:
            draw_hgrid(x0, dy, a);
            break;
        case H_PODCASTS:
            if (pod.any)
                draw_pod(x0, dy, a);
            else if (pod_known)
                draw_empty_help(x0, dy, a, art_podcasts, "No Podcasts",
                                "Copy shows to", "Podcasts");
            break;
        case H_BOOKS:
            if (bk.count)
                draw_book(x0, dy, a);
            else if (bk_known)
                draw_empty_help(x0, dy, a, art_audiobooks, "No Audiobooks",
                                "Copy books to", "Audiobooks");
            break;
        case H_PLAYLISTS:
            if (!n_playlists)
                break;
            fmt_count(buf, sizeof(buf), n_playlists, "playlist");
            text_a(x0 + (LCD_WIDTH - HPANEL_X - text_w(buf, F_LISTB)) / 2, y, buf,
                   F_LISTB, C_MUTED, a);
            break;
        default:
            break;      /* Settings: nothing to show */
    }
}

/* the panel, dx off its place, rounded on its left side; each entry's
   content slides a short way and fades with its row's distance from the
   selection, so the wheel moves it the way it moves the menu */
void draw_hpanel(int dx, int alpha)
{
    static const unsigned char round[4] = { 2, 1, 0, 0 };
    int x0 = HPANEL_X + dx;
    if (x0 >= LCD_WIDTH || alpha <= 0)
        return;
    unsigned bg = mix(C_BG, C_SURFACE, alpha);
    fill(x0 + 4, 0, LCD_WIDTH - x0 - 4, LCD_HEIGHT, bg);
    fill(x0, 4, 4, LCD_HEIGHT - 8, bg);
    for (int r = 0; r < 4; r++)
    {
        fill(x0 + round[r], r, 4 - round[r], 1, bg);
        fill(x0 + round[r], LCD_HEIGHT - 1 - r, 4 - round[r], 1, bg);
    }
    for (int k = 0; k < hcol.count; k++)
    {
        int d = k * 256 - hcol.pos;
        if (d <= -256 || d >= 256)
            continue;
        draw_hcontent(home_ent[k], x0, HP_SLIDE * d / 256,
                      alpha * (256 - (d < 0 ? -d : d)) / 256);
    }
}
