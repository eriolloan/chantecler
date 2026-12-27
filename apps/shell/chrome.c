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

/* The chrome around the lists: the status bar, the title and the
   header under it, the bar the database's work puts in that header,
   and the toasts at the foot of the screen.

   None of it owns a screen: the frame draws these over whatever is
   showing, so they read the live state and never write it. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/art.h"
#include "shell/layout.h"
#include "shell/widgets.h"
#include "shell/chrome.h"
#include "shell/rows.h"

/* ---------- drawing: chrome ---------- */
/* at an opacity: the parts never overlap, so none is blended twice */
void draw_note(int x, int y, int w, int h, unsigned col, int a)
{
    int cx = x + w / 2, cy = y + h / 2;
    fill_a(cx - 2, cy - 16, 4, 26, col, a);     /* stem */
    fill_a(cx + 2, cy - 16, 10, 7, col, a);     /* flag */
    fill_a(cx - 11, cy + 4, 9, 9, col, a);      /* head */
    fill_a(cx - 2, cy + 10, 2, 3, col, a);      /* head, under the stem */
}

void draw_statusbar(int w)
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

/* title per level: a muted prefix then the name; a section is titled by
   its entry on home, a settings category and In Progress by the section
   then their name */
const char *sub_pre(void)
{
    return ui.section == H_SETTINGS ? "Settings " : "Podcasts ";
}
void title_of(int d, const char **pre, const char **name)
{
    *pre = "";
    if (d < 0)
    {
        /* the picker's own title, kept by the scene leaving addt_close:
           the live state is the playlist's again */
        *name = "Add Tracks";
        return;
    }
    *name = addt_on() ? "Add Tracks" : home_names[ui.section];
    if (d >= 1 && subtitled())
    {
        *pre = sub_pre();
        *name = cols[0].items[cols[0].sel].name;
    }
}

/* where the selected row's label rests on level 0: what its part of the
   title grows from */
void sub_label_at(int *x, int *y)
{
    const struct column *c = &cols[0];
    struct slotpos s = slot(0, 0);
    int above = 0;
    for (int i = 0; i < c->sel; i++)
        above += row_h(c, i);
    int h = row_h(c, c->sel), rh = h - pq_gap(c, c->sel);
    int top = slot_top(&s, above, 0, h, h, pq_gap(c, c->sel));
    *x = s.x + TEXT_INSET + SEL_INDENT + lead_w(c);
    *y = top + (c->two ? (rh - lead(F_LIST) - font_h[F_ROW2]) / 2
                       : (rh - font_h[F_LIST]) / 2);
}

/* ---------- toasts ---------- */
/* What the core and the interface tell: a dark block at the bottom, an
   icon (the kind's colour; the kind's glyph, or the message's own) and
   one or two lines. It rises in, holds its kind's time, fades out; a new
   one replaces it. In the interface it never blocks: the buttons act on
   the screen below. Over a core screen it holds the core's thread, as
   the core's splash did, and gives the screen back as it found it. A
   wait (the core's splash left up while it works, or its progress bar)
   is drawn at once and stays until the screen is drawn again. */
static struct toast toast;
static bool toast_on;

/* the interface's own: shown over its frames from the next one */
void toast_show(int kind, int icon, const char *title, const char *detail)
{
    toast.kind = kind;
    toast.icon = icon;
    toast.bar = -1;
    rb->strlcpy(toast.title, title, sizeof(toast.title));
    rb->strlcpy(toast.detail, detail ? detail : "", sizeof(toast.detail));
    toast.env = toast_env(kind, NOW_US());
    toast_on = true;
}

/* coming in or fading out: frames to draw */
bool toast_moving(unsigned long now)
{
    return toast_on && env_moving(&toast.env, now);
}

/* over the frame just drawn */
void toast_frame(unsigned long now)
{
    int dy, vis;
    if (!toast_on)
        return;
    if (!toast_at(&toast.env, now, &dy, &vis))
        toast_on = false;
    else
        toast_draw(&toast, dy, vis);
}

/* the core's playlist would not start: the file it keeps the queue in
   could not be written, or the playlist asked for read */
void play_failed(bool reading)
{
    toast_show(TK_ERROR, TI_KIND, "Can't start playback",
               reading ? "The playlist couldn't be read"
                       : "The playlist file couldn't be written");
}

/* ---------- the database being built: a bar in the header ---------- */
/* -1: not at work; else how far, 0..256, or BAR_UNKNOWN */
static int db_progress(void)
{
    struct tagcache_stat *st = rb->tagcache_get_stat();
    if (!st)
        return -1;
    if (st->commit_step > 0)
        return (st->commit_step - 1) * 256 / MAX(1, tagcache_get_max_commit_step());
    if (st->ready || st->processed_entries <= 0)
        return -1;
    return st->progress >= 0 ? st->progress * 256 / 100 : BAR_UNKNOWN;
}

/* the same, an update scan included: it counts no files ahead */
int db_wait(void)
{
    int w = db_progress();
    struct tagcache_stat *st = rb->tagcache_get_stat();
    return w == -1 && st && st->updating ? BAR_UNKNOWN : w;
}

/* the database at work, or its last changes not yet taken in: a list
   read now could miss them */
bool db_pending(void)
{
    struct tagcache_stat *st = rb->tagcache_get_stat();
    return db_wait() != -1 || (st && st->generation != db_gen_seen);
}

/* Music's, the shows' and the books' headers: while the database works,
   their count line says so, its bar after it */
void hdr_db(int d)
{
    int w = db_wait();
    if (w == -1)
        return;
    rb->strlcpy(hdrs[d].count, "Updating library", sizeof(hdrs[d].count));
    hdrs[d].busy = true;
    hdrs[d].wait = w;
}

void draw_title(int x, int d, int alpha)
{
    const char *pre, *name;
    title_of(d, &pre, &name);
    if (pre[0])
    {
        text_a(x, TITLE_Y, pre, F_TITLE, C_MUTED, alpha);
        x += text_w(pre, F_TITLE);
    }
    text_a(x, TITLE_Y, name, F_TITLE, C_FG, alpha);
}

void draw_count(int d, int x, int y, int alpha)
{
    const struct header *h = &hdrs[d];
    if (h->count[0])
        text_a(x, y, h->count, F_SUB, h->hot ? C_ACCENT : C_MUTED, alpha);
    if (h->busy)        /* the work under way, after its name */
        w_bar(x + text_w(h->count, F_SUB) + 8,
              y + (font_h[F_SUB] - BAR_H) / 2 + 1, HDR_BAR_W, BAR_H, 0, h->wait, 256,
              mix(C_BG, C_TRACK, alpha), mix(C_BG, C_ACCENT, alpha));
}

void draw_header(int d, int x, int y, int alpha)
{
    const struct header *h = &hdrs[d];
    for (int l = 0; l < h->lines; l++, y += lead(h->font))
        text_a(x, y, h->ctx[l], h->font, C_FG, alpha);
    if (h->sub[0])
    {
        text_a(x, y, h->sub, F_SUB, C_FG, alpha);
        y += lead(F_SUB);
    }
    if (!h->apart)
        draw_count(d, x, y, alpha);
}
/* what the loop asks of the toast, in place of its state */
void toast_clear(void) { toast_on = false; }
bool toast_up(void) { return toast_on; }

/* the frames' timeout, shortened to the moment the toast must fade */
int toast_tmo(int tmo, unsigned long now)
{
    if (!toast_on)
        return tmo;
    return clampi(env_due(&toast.env, now) * HZ / 1000 + 1, 1, tmo);
}

