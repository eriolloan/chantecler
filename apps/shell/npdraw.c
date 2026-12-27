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

/* Now Playing: the sheet over the browser -- its cover, its words,
   its progress, the chips under them -- Up next drawn over it, and the
   quick screen, the band of buttons a long MENU brings up.

   The backlight's easing lives here too: the quick screen's first
   button is the one that sets it. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/art.h"
#include "shell/chrome.h"
#include "shell/eq.h"
#include "shell/layout.h"
#include "shell/loaders.h"
#include "shell/playlists.h"
#include "shell/queue.h"
#include "shell/rows.h"
#include "shell/stats.h"
#include "shell/widgets.h"
#include "shell/npdraw.h"

#define NCHIPS 3
#define QS_CELL_H   48
static const struct settings_list *chip_set[2];     /* shuffle, repeat */
static int sleep_idx;
static const short sleep_min[] = { 0, 15, 30, 45, 60, 90, 120 };

/* ---------- drawing: Now Playing panel ---------- */
/* a volume as the overlay words it, 0..100 */
int vol_pct(int v)
{
    int vmin = rb->sound_min(SOUND_VOLUME), vmax = rb->sound_max(SOUND_VOLUME);
    return (v - vmin) * 100 / (vmax - vmin);
}

/* the playing track's entry, read without the audio thread's lock: the
   entry audio_current_track() returns lives at a fixed address, but the
   call itself refreshes it under id3_mutex and can wait seconds on the
   audio thread's disk I/O mid-buffering — the loop asks every pass. The
   address is taken once, at setup while audio is idle; a field caught
   mid-rewrite lasts one frame. */
static struct mp3entry *live_id3;

struct mp3entry *playing_id3(void)
{
    if (!(rb->audio_status() & AUDIO_STATUS_PLAY))
        return NULL;
    if (!live_id3)
        live_id3 = rb->audio_current_track();
    return live_id3;
}

/* the chips' settings, found once at setup */
void np_setup(void)
{
    /* the entry's fixed address, taken while nothing contends for it */
    if (!(rb->audio_status() & AUDIO_STATUS_PLAY))
        live_id3 = rb->audio_current_track();
    chip_set[0] = rb->find_setting(&rb->global_settings->playlist_shuffle);
    chip_set[1] = rb->find_setting(&rb->global_settings->repeat_mode);
}

/* brightness glides: the wheel moves the target (the saved setting), the
   applied value closes a quarter of the gap each beat — far is fast, near
   is slow — so the cursor and the backlight follow the hand's pace and
   settle without trailing, and a stalled frame delays nothing: the next
   beat catches up */
#define LIGHT_UNIT_US 10000     /* the pursuit's beat, 10 ms */
static int light_cur = -1;
static unsigned long light_t;   /* the sweep's clock, loop time */
static bool light_sync;         /* easing just began: set the clock first */
bool light_easing(void)
{
    return light_cur >= 0 && light_cur != rb->global_settings->brightness;
}
bool light_step(unsigned long t)
{
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    if (!light_easing())
        return false;
    if (light_sync)
    {
        light_sync = false;     /* the loop may have slept until the event */
        light_t = t;
        return true;
    }
    int units = (int)((t - light_t) / LIGHT_UNIT_US);
    if (units)
    {
        light_t += (unsigned long)units * LIGHT_UNIT_US;
        int tgt = rb->global_settings->brightness;
        while (units-- && light_cur != tgt)
        {
            int d = tgt - light_cur;
            int mag = (d < 0 ? -d : d) / 4;
            if (!mag)
                mag = 1;
            light_cur += d < 0 ? -mag : mag;
        }
        rb->backlight_set_brightness(light_cur);
    }
    return true;    /* a frame shows the gauge's position, easing goes on */
#else
    (void)t;
    return false;
#endif
}

void light_by(int dir)
{
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    if (light_cur < 0)
        light_cur = rb->global_settings->brightness;
    if (!light_easing())
        light_sync = true;      /* starting: sync the clock to the loop's */
    int v = clampi(rb->global_settings->brightness + 2 * dir,
                   MIN_BRIGHTNESS_SETTING, MAX_BRIGHTNESS_SETTING);
    rb->global_settings->brightness = v;    /* light_step walks to it */
#else
    (void)dir;
#endif
}

int light_pct(void)
{
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    int v = light_easing() ? light_cur : rb->global_settings->brightness;
    return (v - MIN_BRIGHTNESS_SETTING) * 100
           / (MAX_BRIGHTNESS_SETTING - MIN_BRIGHTNESS_SETTING);
#else
    return 100;
#endif
}


void draw_np_meta(int x0, int y, int a)
{
    struct mp3entry *id3 = shown_id3();
    char buf[64], l[2][64];
    int lines;
    /* resuming: the track is not loaded yet, its tags are known */
    bool waiting = !id3 && resume_ok;
    if (waiting)
        id3 = &resume_id3;
    /* a book's chapter: its name, the book's author and title, where the
       book stands */
    int ch = id3 && !waiting ? book_live_at(&bcol, id3) : -1;
    const char *title = ch >= 0 ? bcol.items[ch].name
                      : id3 && id3->title ? id3->title
                      : waiting ? leaf_name(resume_path)
                      : id3 ? leaf_name(id3->path) : "Nothing playing";
    int rest;
    wrap2(title, F_HEAD, 164, l, &lines, &rest);
    /* the cut line scrolls, on Now Playing at rest */
    bool scroll = rest >= 0 && a == 256 && ui.np_open && !ui.q_open && !ui.tk_on && !ui.view
                  && !vol_shown && !ui.qs_open;
    for (int i = 0; i < lines; i++, y += font_h[F_HEAD])
        if (!(scroll && i == (rest > 0)
              && scr_text(SCR_NP, (uintptr_t)title + rest, x0 + 140, y, 164,
                          title + rest, F_HEAD, mix(C_BG, C_FG, a))))
            text(x0 + 140, y, l[i], F_HEAD, mix(C_BG, C_FG, a));
    y += 2;
    if (!id3)
        return;
    const char *ar = ch >= 0 ? (bcol.author ? bcol.author : "") : id3->artist ? id3->artist : "";
    const char *alb = ch >= 0 ? (bcol.title ? bcol.title : "") : id3->album ? id3->album : "";
    text(x0 + 140, y, fitted(ar, fit_len(ar, F_SUB, 164)), F_SUB, mix(C_BG, C_FG, a));
    y += font_h[F_SUB] + 2;
    text(x0 + 140, y, fitted(alb, fit_len(alb, F_SUB, 164)), F_SUB, mix(C_BG, C_MUTED, a));
    y += font_h[F_SUB] + 8;
    if (ch >= 0)
    {
        int m = bcol.count > 1 ? rb->snprintf(buf, sizeof(buf), "Chapter %d of %d \xc2\xb7 ",
                                              ch + 1, bcol.count) : 0;
        long left = book_left(&bcol);
        left_str(buf + m, sizeof(buf) - m, left ? EP_PROG : EP_DONE, left, true);
        text(x0 + 140, y, fitted(buf, fit_len(buf, F_CAP, 164)), F_CAP, mix(C_BG, C_MUTED, a));
        return;
    }
    if (waiting || pend_on)     /* the queue is not this track's yet */
        return;
    rb->snprintf(buf, sizeof(buf), "%d of %d",
                 rb->playlist_get_display_index(), rb->playlist_amount());
    text(x0 + 140, y, buf, F_CAP, mix(C_BG, C_MUTED, a));
}

/* the playing book's chapter at el ms when it is a part of the file */
const struct item *file_chapter(const struct mp3entry *id3, long el)
{
    int k = chapter_at(&bcol, id3, el);
    return k >= 0 && bcol.items[k].seek >= 0 ? &bcol.items[k] : NULL;
}

/* transport; a lookup thickens the bar and moves a thumb */
void draw_np_prog(int x0, int y, int a)
{
    struct mp3entry *id3 = shown_id3();
    char buf[32];
    unsigned long el = id3 ? id3->elapsed : 0, len = id3 ? id3->length : 0;
    if (!id3 && resume_ok)
    {
        /* a resume shown before PLAY starts it: the bar stands where
           playback will pick up */
        el = rb->global_status->resume_elapsed;
        len = resume_id3.length;
    }
    if (ui.seek_on)
        el = ui.seek_ms;
    /* a chapter of a file: its own part of it */
    const struct item *fc = file_chapter(id3, el);
    if (fc)
    {
        el = el > (unsigned long)fc->seek ? MIN(el - fc->seek, (unsigned long)fc->len) : 0;
        len = fc->len;
    }
    int th = met->prog_h + (ui.seek_on ? 2 : 0), ty = y + 2 - th / 2;
    int r = met->radius ? th / 2 : 0;
    w_bar(x0 + 16, ty, 288, th, r, el, len,
          mix(C_BG, C_SURFACE, a), mix(C_BG, C_ACCENT, a));
    if (ui.seek_on)
    {
        int fw = len ? (int)(288ull * el / len) : 0;
        fill_r(x0 + 16 + MIN(fw, 284), y - 5, 4, 14, r ? 2 : 0, mix(C_BG, C_FG, a), 256);
    }
    rb->snprintf(buf, sizeof(buf), "%lu:%02lu", el / 60000, el / 1000 % 60);
    text(x0 + 16, y + 10, buf, ui.seek_on ? F_LISTB : F_CAP,
         mix(C_BG, ui.seek_on ? C_FG : C_MUTED, a));
    unsigned long rem = len > el ? len - el : 0;
    rb->snprintf(buf, sizeof(buf), "-%lu:%02lu", rem / 60000, rem / 1000 % 60);
    text_right(x0 + 304, y + 10, buf, F_CAP, mix(C_BG, C_MUTED, a));
}

static void qs_cell(int x, int y, int w, const char *cap, const char *val, int fr,
                    bool chev, bool on, int a);

/* the speed is the core's spoken-word speed: its chip is there only while
   a podcast or an audiobook plays */
int np_nchips(void)
{
    struct mp3entry *id3 = shown_id3();
    return id3 && rb->dsp_timestretch_available()
           && rb->path_matches_autoresume(id3->path) ? NCHIPS : NCHIPS - 1;
}

static const char *npb_shuffle_val(int arg, char *buf, size_t n)
{
    (void)arg; (void)buf; (void)n;      /* the setting says Yes / No */
    return rb->global_settings->playlist_shuffle ? "On" : "Off";
}
static void npb_shuffle_act(int arg)
{
    (void)arg;
    rb->option_select_next_val(chip_set[0], false, true);
    rb->settings_save();
}
/* the wheel stops at the ends: right of On, left of Off, nothing moves */
static void npb_shuffle_step(int arg, int d)
{
    if (rb->global_settings->playlist_shuffle != (d > 0))
        npb_shuffle_act(arg);
}

static const char *npb_repeat_val(int arg, char *buf, size_t n)
{
    (void)arg;
    return rb->option_get_valuestring(chip_set[1], buf, n,
                                      rb->global_settings->repeat_mode);
}
/* off, one, all: the wheel widens the repeat as it goes right */
static const signed char repeat_ring[] = { REPEAT_OFF, REPEAT_ONE, REPEAT_ALL };
static int npb_repeat_at(void)
{
    return rb->global_settings->repeat_mode == REPEAT_OFF ? 0
         : rb->global_settings->repeat_mode == REPEAT_ONE ? 1 : 2;
}
static void npb_repeat_go(int at)
{
    int m = repeat_ring[at];
    if (m == rb->global_settings->repeat_mode)
        return;
    rb->global_settings->repeat_mode = m;
    if (chip_set[1]->choice_setting->option_callback)
        chip_set[1]->choice_setting->option_callback(m);
    rb->settings_save();
}
/* the wheel stops at the ends; the click goes round */
static void npb_repeat_step(int arg, int d)
{ (void)arg; npb_repeat_go(clampi(npb_repeat_at() + (d < 0 ? -1 : 1), 0, 2)); }
static void npb_repeat_act(int arg)
{ (void)arg; npb_repeat_go((npb_repeat_at() + 1) % 3); }

static const char *npb_speed_val(int arg, char *buf, size_t n)
{
    (void)arg; (void)buf; (void)n;
    static const char *const speeds[] = { "1x", "1.25x", "1.5x", "1.75x", "2x" };
    return speeds[clampi((rb->global_settings->podcast_speed - 100) / 25, 0, 4)];
}
static void npb_speed_set(int v)
{
    rb->global_settings->podcast_speed = v;
    rb->dsp_set_timestretch(PITCH_SPEED_100 * v / 100);
    rb->settings_save();
}
/* the wheel stops at the ends; the click goes round */
static void npb_speed_step(int arg, int d)
{ (void)arg; npb_speed_set(clampi(rb->global_settings->podcast_speed + 25 * d, 100, 200)); }
static void npb_speed_act(int arg)
{
    (void)arg;
    int v = rb->global_settings->podcast_speed + 25;
    npb_speed_set(v > 200 ? 100 : v);
}

static const struct qs_btn np_chip_btns[NCHIPS] = {
    { "Shuffle", npb_shuffle_val, NULL, npb_shuffle_step, npb_shuffle_act, 0, 0 },
    { "Repeat", npb_repeat_val, NULL, npb_repeat_step, npb_repeat_act, 0, 0 },
    { "Speed", npb_speed_val, NULL, npb_speed_step, npb_speed_act, 0, 0 },
};

const struct qs_btn *np_chip_at(int i) { return &np_chip_btns[i]; }

void draw_np_chips(int x0, int y, int a)
{
    char buf[16];
    int n = np_nchips(), cw = 288 / n;
    rb->lcd_set_foreground(mix(C_BG, C_SEP, a));
    rb->lcd_hline(x0 + 16, x0 + 303, y);
    for (int i = 0; i < n; i++)
    {
        const struct qs_btn *b = &np_chip_btns[i];
        qs_cell(x0 + 16 + i * cw, y + 2, cw, b->cap, b->val(b->arg, buf, sizeof(buf)),
                -1, false, ui.np_quick && i == ui.np_chip, a);
    }
}

/* the queue, over Now Playing; its menu, as a level more: the rows go
   passive on the left, the header names the row the menu is for */
void draw_queue(int x0, int py)
{
    char buf[24];
    fill(x0, py, LCD_WIDTH - x0, LCD_HEIGHT - py, C_BG);
    int m = ease(qm_p);
    int y = py + 6, hw = LCD_WIDTH - 2 * HOME_X;
    if (m < 256)
    {
        int a = 256 - m;
        text(x0 + HOME_X, y, q_book ? "Chapters" : "Up next", F_HEAD, mix(C_BG, C_FG, a));
        if (q_book)
            rb->snprintf(buf, sizeof(buf), "%d of %d",
                         book_live_at(&bcol, playing_id3()) + 1, bcol.count);
        else
            rb->snprintf(buf, sizeof(buf), "%d of %d",
                         rb->playlist_get_display_index(), q_amount);
        text(x0 + HOME_X, y + lead(F_HEAD), buf, F_SUB, mix(C_BG, C_MUTED, a));
    }
    if (m > 0 && qm_k < qcol.count)
    {
        const struct item *it = &qcol.items[qm_k];
        const char *nm = it->name ? it->name : "";
        text(x0 + HOME_X, y, fitted(nm, fit_len(nm, F_HEAD, hw)), F_HEAD, mix(C_BG, C_FG, m));
        if (it->sub)
            text(x0 + HOME_X, y + lead(F_HEAD), fitted(it->sub, fit_len(it->sub, F_SUB, hw)),
                 F_SUB, mix(C_BG, C_MUTED, m));
    }
    int top = y + lead(F_HEAD) + font_h[F_SUB] + 6;
    struct slotpos wide = { x0 + LIST_L, LIST_R - LIST_L, top, 150, 256, 256, 0 };
    if (!m)
    {
        draw_column(&qcol, &wide, &wide, 256, 256, 256, 0, 0);
        return;
    }
    /* both on the focus line, so the rows above the menu's show */
    struct slotpos pas = { x0 + PASSIVE_X, COL_W, top, FOCUS_Y, 256, 0, 256 };
    draw_column(&qcol, &wide, &pas, m, 256 - m, 256, 0, 0);
    struct slotpos act = { x0 + ACTIVE_X, COL_W, top, pas.focus, 256, 0, 0 };
    struct slotpos off = act;
    off.x = LCD_WIDTH + 8;
    draw_column(&qmcol, &off, &act, m, 256, 256, 0, 0);
}

/* Audio Effects is on the quick screen while there is playback */
static bool qs_fx_ok(void) { return rb->audio_status() & AUDIO_STATUS_PLAY; }
int qs_cells(void) { return ui.qs_page ? 4 : qs_fx_ok() ? 3 : 2; }

/* the settings of the quick screen's Audio Effects, cells 1 to 3 */
static const struct settings_list *qs_fx_set(int i)
{
    return prow_setting(&fx_rows[i == 1 ? 2 : i == 2 ? 3 : 4]);
}

/* ---------- the quick screens' buttons ---------- */

static int qsb_light_gauge(int arg) { (void)arg; return light_pct() * 256 / 100; }
static void qsb_light_step(int arg, int d) { (void)arg; light_by(d); }

static const char *qsb_sleep_val(int arg, char *buf, size_t n)
{
    (void)arg;
    int left = rb->get_sleep_timer();
    if (left <= 0)
        return "Off";
    rb->snprintf(buf, n, "%d min", (left + 59) / 60);
    return buf;
}
static void qsb_sleep_set(int idx)
{
    sleep_idx = idx;
    rb->set_sleeptimer_duration(sleep_min[sleep_idx]);
}
static void qsb_sleep_step(int arg, int d)
{ (void)arg; qsb_sleep_set(clampi(sleep_idx + d, 0, (int)ARRAYLEN(sleep_min) - 1)); }
static void qsb_sleep_act(int arg)
{ (void)arg; qsb_sleep_set((sleep_idx + 1) % (int)ARRAYLEN(sleep_min)); }

static const char *qsb_fx_val(int arg, char *buf, size_t n)
{ (void)arg; (void)buf; (void)n; return "Effects"; }
static void qsb_fx_act(int arg) { (void)arg; qs_page_go(1); }

static const char *qsb_eq_val(int arg, char *buf, size_t n)
{ (void)arg; (void)buf; (void)n; return eq_name(); }
static void qsb_eq_act(int arg) { (void)arg; qs_eq(); }

static const char *qsb_set_val(int arg, char *buf, size_t n)
{
    const struct settings_list *s = qs_fx_set(arg);
    return rb->option_get_valuestring(s, buf, n, *(int *)s->setting);
}
static void qsb_set_step(int arg, int d)
{
    setting_step(qs_fx_set(arg), d < 0 ? -1 : 1, d < 0 ? -d : d);
    rb->settings_save();
}
static void qsb_set_act(int arg)
{
    rb->option_select_next_val(qs_fx_set(arg), false, true);
    rb->settings_save();
}

static const struct qs_btn qs_main_btns[] = {
    { "Light", NULL, qsb_light_gauge, qsb_light_step, NULL, 0, 0 },
    { "Sleep", qsb_sleep_val, NULL, qsb_sleep_step, qsb_sleep_act, 0, 0 },
    { "Audio", qsb_fx_val, NULL, NULL, qsb_fx_act, 0, 1 },
};
static const struct qs_btn qs_fx_btns[] = {
    { "Equalizer", qsb_eq_val, NULL, NULL, qsb_eq_act, 0, 1 },
    { "Bass Depth", qsb_set_val, NULL, qsb_set_step, qsb_set_act, 1, 0 },
    { "Ear Fatigue Reduction", qsb_set_val, NULL, qsb_set_step, qsb_set_act, 2, 0 },
    { "Volume Leveling", qsb_set_val, NULL, qsb_set_step, qsb_set_act, 3, 0 },
};

const struct qs_btn *qs_btn_at(int i)
{ return ui.qs_page ? &qs_fx_btns[i] : &qs_main_btns[i]; }

/* a cell: its caption, then its value or slider (fr >= 0), a chevron
   where it opens a screen */
static void qs_cell(int x, int y, int w, const char *cap, const char *val, int fr,
                    bool chev, bool on, int a)
{
    if (on)
        fill_r(x, y, w, QS_CELL_H, met->radius, mix(C_BG, C_SEL, a), 256);
    text(x + 6, y + 5, cap, F_CAP, mix(C_BG, on ? C_ONSEL : C_MUTED, a));
    if (fr >= 0)
    {
        w_slide(x + 6, y + 23, w - 12, fr, on, false, a);
        return;
    }
    unsigned c = mix(C_BG, on ? C_ONSEL : C_FG, a);
    text(x + 6, y + 21, val, F_LIST, c);
    if (chev)
        text_right(x + w - 8, y + 21, ">", F_LIST, c);
}

/* the quick screen, over everything: the page's buttons on a grid, up
   to two to a row on the effects page */
void draw_qs(int y, int a)
{
    char buf[24];
    fill(0, y, LCD_WIDTH, LCD_HEIGHT - y, C_BG);
    rb->lcd_set_foreground(mix(C_BG, C_SEP, a));
    rb->lcd_hline(0, LCD_WIDTH - 1, y);
    int n = qs_cells(), cols = ui.qs_page ? 2 : n, w = (LCD_WIDTH - 32) / cols;
    for (int i = 0; i < n; i++)
    {
        const struct qs_btn *b = qs_btn_at(i);
        const char *v = b->val ? b->val(b->arg, buf, sizeof(buf)) : NULL;
        qs_cell(16 + i % cols * w, y + 8 + i / cols * QS_CELL_H, w, b->cap, v,
                b->val ? -1 : b->gauge(b->arg), b->chev, i == ui.qs_sel, a);
    }
}
