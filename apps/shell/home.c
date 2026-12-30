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
#include "shell/drive.h"
#include "shell/grid.h"
#include "shell/home.h"
#include "shell/input.h"
#include "shell/toast_art.h"
#include "shell/layout.h"
#include "shell/loaders.h"
#include "shell/playlists.h"
#include "shell/queue.h"
#include "shell/rows.h"
#include "shell/shows.h"
#include "shell/stats.h"
#include "shell/widgets.h"

/* ---------- drawing: home ---------- */
bool title_morph;    /* this frame the selected label is the title's */
bool pod_known, bk_known;    /* restored or walked: empty is empty */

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
        snprintf(buf, n, "%d,%03d %s%s", v / 1000, v % 1000, noun, pl);
    else
        snprintf(buf, n, "%d %s%s", v, noun, pl);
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
    strlcpy(tmp, s, sizeof(tmp));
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
        if (cur && !strcasecmp(db_rel(cur->path), db_rel(pod.path)))
            left = (int)ms_min((long)cur->length - (long)cur->elapsed);
        snprintf(buf, sizeof(buf), "%d min left", left);
        hp_line(x, y, w, buf, F_SUB, C_MUTED, a);
    }
    if (db_updating)
        strlcpy(buf, "Updating library", sizeof(buf));
    else
        snprintf(buf, sizeof(buf), "%d unplayed", pod.unread);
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
        if (cur && is_book_file(cur->path) && !strcasecmp(db_rel(cur->path), db_rel(bk.path)))
            left = bk.left_other + MAX(0, (long)cur->length - (long)cur->elapsed);
        dur_str(d, sizeof(d), left);
        /* a stand-in was never started: its whole length, no countdown */
        if (left <= 0)
            strlcpy(buf, "Finished", sizeof(buf));
        else
            snprintf(buf, sizeof(buf), bk.heard ? "%s left" : "%s", d);
        hp_line(x, y, w, buf, F_SUB, C_MUTED, a);
    }
    if (db_updating)
        strlcpy(buf, "Updating library", sizeof(buf));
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
        snprintf(seen, sizeof(seen), "%d files checked", db_checked);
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

/* ---------- its state ---------- */
const char *const home_names[H_COUNT] = {
    "Now Playing", "Music", "Podcasts", "Audiobooks", "Playlists", "Settings",
};
struct column hcol;              /* the home menu */
struct item home_items[H_COUNT];
int home_ent[H_COUNT];           /* row -> entry: Now Playing drops out
                                           when nothing plays nor can resume */
struct podpanel pod;
struct bookpanel bk;

/* the pod/book panels walk every filename in the database: disk reads
   entry by entry even with the database in RAM, seconds when the drive
   is busy behind the streaming queue (3-6 s measured on device). Owed
   walks go a slice per pass (sw_step). */
unsigned scans_owed;

/* ---------- the panels' walks, and what home reads at start ---------- */
/* the panels' walks, a slice per pass (sw_step): over every filename
   the first time, an entry a disk read, 0.5-1.5 s on device — never
   taken in one pass, the files of other kinds read past included; then
   over the episodes or the books the walk found (fw_cache), off the
   disk altogether. The pod walk keeps the podcast heard last; the
   book walk the book heard last, then a second pass sums its files'
   time left. Nothing heard yet: the newest stands in. */
#define SW_BUDGET 8000ul            /* one pass's slice, in us */
enum { SW_IDLE, SW_POD, SW_BOOK, SW_BOOK_LEFT };
static struct {
    int phase;
    bool searching;
    bool disk;                      /* this phase reads the disk */
    unsigned run;                   /* the owe this walk serves */
    struct tagcache_search tcs;
    struct fwalk w;                 /* the episodes or the books only */
    struct fwlist l;                /* its finds, walking every file */
    struct podpanel p;              /* scratch: committed when done */
    struct bookpanel b;
    uint32_t keys[BOOKS_MAX];
    long best, best_mt;
} sw;

void sw_stop(void)
{
    if (sw.searching)
        tagcache_search_finish(&sw.tcs);
    sw.searching = false;
    scans_owed |= sw.run;           /* still owed, walked again later */
    sw.run = 0;
    sw.phase = SW_IDLE;
}

/* a phase opened; false when the database will not take a search */
static bool sw_begin(int phase)
{
    sw.phase = phase;
    sw.disk = fw_cold(phase == SW_POD ? FW_EP : FW_BOOK);
    sw.best = phase == SW_POD ? -1 : 0;
    sw.best_mt = -1;
    if (phase == SW_POD)
        memset(&sw.p, 0, sizeof(sw.p));
    else if (phase == SW_BOOK)
        memset(&sw.b, 0, sizeof(sw.b));
    sw.searching = fw_begin(&sw.w, phase == SW_POD ? FW_EP : FW_BOOK, &sw.tcs, &sw.l);
    if (!sw.searching)
        sw_stop();
    return sw.searching;
}

static void sw_pod_one(const char *path)
{
    if (!is_episode(path))
        return;
    struct epinfo e;
    ep_read(&sw.tcs, path, playing_id3(), &e);
    sw.p.unread += e.state == EP_NEW;
    sw.p.any = true;
    if (e.last < sw.best || (e.last == sw.best && e.mtime <= sw.best_mt))
        return;
    sw.best = e.last;
    sw.best_mt = e.mtime;
    sw.p.in_prog = e.state == EP_PROG;
    sw.p.left_min = (int)ms_min(e.len - e.at);
    strlcpy(sw.p.path, path, sizeof(sw.p.path));
    if (!entry_tag(&sw.tcs, tag_title, sw.p.ep, sizeof(sw.p.ep)))
        strlcpy(sw.p.ep, strrchr(sw.p.path, '/') + 1, sizeof(sw.p.ep));
    sw.p.key = ep_show(&sw.tcs, sw.p.path, sw.p.show, sizeof(sw.p.show));
}

static void sw_book_one(const char *path)
{
    if (!is_book_file(path))
        return;
    struct epinfo e;
    ep_read(&sw.tcs, path, playing_id3(), &e);
    uint32_t key = entry_book(&sw.tcs, path, fn_buf, sizeof(fn_buf));
    int k = 0;
    while (k < sw.b.count && sw.keys[k] != key)
        k++;
    if (k == sw.b.count && k < BOOKS_MAX)
        sw.keys[sw.b.count++] = key;
    if (e.state == EP_NEW || e.last <= sw.best)
    {
        if (sw.b.heard || e.mtime <= sw.best_mt)
            return;
        sw.best_mt = e.mtime;       /* the stand-in */
    }
    else
    {
        sw.best = e.last;
        sw.b.heard = true;
    }
    sw.b.key = key;
    strlcpy(sw.b.title, fn_buf, sizeof(sw.b.title));
    strlcpy(sw.b.path, path, sizeof(sw.b.path));
}

static void sw_left_one(const char *path)
{
    if (!is_book_file(path))
        return;
    if (entry_book(&sw.tcs, path, fn_buf, sizeof(fn_buf)) != sw.b.key)
        return;
    struct epinfo e;
    ep_read(&sw.tcs, path, playing_id3(), &e);
    long left = e.state == EP_DONE ? 0 : e.state == EP_PROG ? MAX(0, e.len - e.at) : e.len;
    if (!strcmp(path, sw.b.path))
        sw.b.left_file = left;
    else
        sw.b.left_other += left;
}

static bool home_db_ready;      /* the scan found the database up */

void home_scan(void)
{
    unsigned long t0 = NOW_US();
    struct tagcache_stat *st = tagcache_get_stat();
    home_db_ready = st && st->ready;
    if (st && st->ready)
    {
        /* the panels' walks, away from the keypress */
        scans_owed |= OWE_POD | OWE_BOOK;
    }
    home_us[0] = NOW_US() - t0;
    home_us[1] = 0;

    n_playlists = pl_count();
}

/* home opened before the database was up (boot, USB just gone): its
   numbers and panels catch up once it is */
bool home_watch(void)
{
    static long due;
    if (home_db_ready || !ui.home_on || !TIME_AFTER(current_tick, due))
        return false;
    due = current_tick + HZ / 2;
    struct tagcache_stat *st = tagcache_get_stat();
    if (!st || !st->ready)
        return false;
    /* counting on the disk database contends with the boot work, and
       the playlists' count reads their folder */
    if (ram_coming() || !disk_up())
        return false;
    home_scan();
    return true;
}

/* a pod walk committed: the panel and the lists under it */
static void sw_pod_done(void)
{
    pod = sw.p;
    pod_known = true;
    pp_mark();
    if (!ui.home_on && ui.section == H_PODCASTS
        && (cols[depth].kind == K_SHOWS || cols[depth].kind == K_EPISODES))
        pod_reload();
}

/* a book walk committed */
static void sw_book_done(void)
{
    bk = sw.b;
    bk_known = true;
    pp_mark();
    struct mp3entry *cur = playing_id3();
    bool is = cur && is_book_file(cur->path);
    if (is)
    {
        char title[8];
        bcol_load(book_of(cur->path, id3_book_tag(cur), title, sizeof(title)));
    }
    if (ui.q_open && q_book)
    {
        if (is && bcol.count > 1)
        {
            qcol.items = bcol.items;
            qcol.count = bcol.count;
            col_place(&qcol, clampi(qcol.sel, 0, bcol.count - 1));
        }
        else
            queue_show(false);
    }
    if (!ui.home_on && ui.section == H_BOOKS
        && (cols[depth].kind == K_BOOKS || cols[depth].kind == K_CHAPTERS))
        book_reload();
}

/* a panel's walk owed or under way: it waits for a quiet disk */
bool sw_busy(void)
{
    return scans_owed || sw.phase != SW_IDLE;
}

/* a slice of the walks owed; true when a panel changed */
bool sw_step(void)
{
    /* a growing buffer is a refill under way: wait it out, the state
       keeps (the drive flag alone looks quiet between its bursts). The
       figure is read without the buffer's lock, held across disk work:
       this very line waited on it 0.6 and 1.5 s on device. */
    static size_t buf_prev;
    size_t used = buf_used_peek();
    bool filling = used > buf_prev;
    buf_prev = used;
    if (filling)
        return false;
    if (sw.phase == SW_IDLE)
    {
        if (!scans_owed)
            return false;
        /* a panel's walk at a time, each begun on its own terms: one
           that reads the disk waits for the database's RAM copy and
           for the drive to be up, one that does not begins at once */
        unsigned run = scans_owed & OWE_POD ? OWE_POD : OWE_BOOK;
        if (fw_cold(run == OWE_POD ? FW_EP : FW_BOOK) && (ram_coming() || !disk_up()))
            return false;
        sw.run = run;
        scans_owed &= ~run;
        unsigned long tb = NOW_US();
        bool ok = sw_begin(run == OWE_POD ? SW_POD : SW_BOOK);
        sw_begin_max = MAX(sw_begin_max, NOW_US() - tb);
        if (!ok)
        {
            scans_owed |= sw.run;   /* the database busy: owed still */
            sw.run = 0;
            return false;
        }
    }
    else if (sw.disk && !disk_up())
        return false;       /* the drive went down under a held walk */
    unsigned long t0 = NOW_US();
    do
    {
        unsigned long te = NOW_US();
        bool later = false;
        if (fw_next_in(&sw.w, t0, SW_BUDGET, &later))
        {
            if (sw.phase == SW_POD)
                sw_pod_one(tcs_buf);
            else if (sw.phase == SW_BOOK)
                sw_book_one(tcs_buf);
            else
                sw_left_one(tcs_buf);
            sw_entry_max = MAX(sw_entry_max, NOW_US() - te);
            continue;
        }
        sw_skip_max = MAX(sw_skip_max, NOW_US() - te);
        if (later)
            return false;   /* the slice went into other kinds' files */
        /* the walk ran out: this phase is done */
        fw_end(&sw.w);
        sw.searching = false;
        if (sw.phase == SW_POD)
            sw_pod_done();
        else if (sw.phase == SW_BOOK && sw.b.path[0]
                 && sw_begin(SW_BOOK_LEFT))
            continue;
        else
            sw_book_done();
        sw.phase = SW_IDLE;
        sw.run = 0;
        if (ui.home_on)
            home_refresh();
        sw_done_max = MAX(sw_done_max, NOW_US() - te);
        return true;
    } while (NOW_US() - t0 < SW_BUDGET);
    return false;
}
