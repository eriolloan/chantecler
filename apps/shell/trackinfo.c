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

/* Track Info, Album Info, Chapter Info: what a context menu tells of a
   track, an album or a chapter. The rows are built once at the open and
   scrolled from there; the screen owns nothing else. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/loaders.h"
#include "shell/trackinfo.h"
#include "shell/widgets.h"

/* ---------- Track Info, Album Info ---------- */
/* what a context menu tells of a track or an album: its tags and its
   file, a row each, the value right; the wheel scrolls them */
#define INFO_MAX    12
#define INFO_ROW    26
static struct {
    const char *title;
    char name[96];
    int n, top;
    struct { const char *lab; char val[48]; } r[INFO_MAX];
} info;
static struct mp3entry info_id3;

static void info_row(const char *lab, const char *val)
{
    if (!val || !val[0] || info.n >= INFO_MAX)
        return;
    info.r[info.n].lab = lab;
    strlcpy(info.r[info.n].val, val, sizeof(info.r[0].val));
    info.n++;
}

static void fmt_length(char *buf, size_t n, unsigned long ms)
{
    unsigned long s = ms / 1000;
    if (s >= 3600)
        snprintf(buf, n, "%lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
    else
        snprintf(buf, n, "%lu:%02lu", s / 60, s % 60);
}

/* a file's tags, the one playing's as playback has it, any other's read
   from the file */
static struct mp3entry *info_id3_of(const char *file)
{
    struct mp3entry *id3 = playing_id3();
    if (id3 && !strcmp(db_rel(id3->path), db_rel(file)))
        return id3;
    id3 = &info_id3;
    memset(id3, 0, sizeof(*id3));
    int fd = open(file, O_RDONLY);
    if (fd >= 0)
    {
        get_metadata(id3, fd, file);
        close(fd);
    }
    return id3;
}

/* what the file is: format, rates, size */
static void info_tech(const struct mp3entry *id3)
{
    char buf[48];
    if (id3->codectype)
        info_row("Format", get_codec_string(id3->codectype));
    if (id3->bitrate)
    {
        snprintf(buf, sizeof(buf), "%s%u kbps", id3->vbr ? "~" : "", id3->bitrate);
        info_row("Bitrate", buf);
    }
    if (id3->frequency)
    {
        snprintf(buf, sizeof(buf), "%lu.%lu kHz", id3->frequency / 1000,
                     id3->frequency % 1000 / 100);
        info_row("Sample Rate", buf);
    }
    if (id3->filesize)
    {
        fmt_size(buf, sizeof(buf), id3->filesize >> 10);
        info_row("Size", buf);
    }
}

static void info_track(const char *file)
{
    char buf[48];
    struct mp3entry *id3 = info_id3_of(file);
    const char *slash = strrchr(file, '/');
    info.title = "Track Info";
    strlcpy(info.name, id3->title ? id3->title : slash ? slash + 1 : file,
                sizeof(info.name));
    info_row("Artist", id3->artist);
    info_row("Album", id3->album);
    if (id3->albumartist && (!id3->artist || strcmp(id3->albumartist, id3->artist)))
        info_row("Album Artist", id3->albumartist);
    info_row("Genre", id3->genre_string);
    if (id3->year > 0)
    {
        snprintf(buf, sizeof(buf), "%d", id3->year);
        info_row("Year", buf);
    }
    if (id3->tracknum > 0)
    {
        snprintf(buf, sizeof(buf), "%d", id3->tracknum);
        info_row("Track", buf);
    }
    if (id3->discnum > 0)
    {
        snprintf(buf, sizeof(buf), "%d", id3->discnum);
        info_row("Disc", buf);
    }
    if (id3->length)
    {
        fmt_length(buf, sizeof(buf), id3->length);
        info_row("Length", buf);
    }
    info_tech(id3);
}

/* a book's chapter: where it stands in the book and how far it was
   heard, then the file it is or is a part of */
static void info_chapter(const struct column *c, int k)
{
    char buf[48];
    const struct item *it = &c->items[k];
    info.title = "Chapter Info";
    strlcpy(info.name, it->name, sizeof(info.name));
    /* Up next's chapters are bcol's rows, the book named there */
    info_row("Book", c->title ? c->title : bcol.title);
    info_row("Author", c->title ? c->author : bcol.author);
    snprintf(buf, sizeof(buf), "%d of %d", k + 1, c->count);
    info_row("Chapter", buf);
    if (it->seek >= 0)      /* a part of its file */
    {
        fmt_length(buf, sizeof(buf), it->seek);
        info_row("Starts At", buf);
    }
    if (it->len > 0)
    {
        fmt_length(buf, sizeof(buf), it->len);
        info_row("Length", buf);
    }
    if (it->sort == EP_NEW)
        strlcpy(buf, "Not started", sizeof(buf));
    else
        left_str(buf, sizeof(buf), it->sort, it->len - it->at, false);
    info_row("Status", buf);
    const char *slash = strrchr(it->file, '/');
    info_row("File", slash ? slash + 1 : it->file);
    info_tech(info_id3_of(it->file));
}

/* an album's, from the database: its tracks and their length */
static void info_album(const struct column *c, int k)
{
    char buf[48];
    struct column t;
    memset(&t, 0, sizeof(t));
    cat_filters(c, k, &t);
    info.title = "Album Info";
    strlcpy(info.name, c->items[k].name, sizeof(info.name));
    struct tagcache_search tcs;
    int count = 0, year = 0;
    unsigned long len = 0;
    bool tagged = false;
    if (tagcache_search(&tcs, tag_title))
    {
        add_filters(&tcs, &t);
        while (tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
        {
            count++;
            len += MAX(0, tagcache_get_numeric(&tcs, tag_length));
            year = MAX(year, (int)tagcache_get_numeric(&tcs, tag_year));
            if (tagged)
                continue;
            tagged = true;
            if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
                info_row("Artist", sub_buf);
            if (entry_tag(&tcs, tag_genre, sub_buf, sizeof(sub_buf)))
                info_row("Genre", sub_buf);
        }
        tagcache_search_finish(&tcs);
    }
    if (year > 0)
    {
        snprintf(buf, sizeof(buf), "%d", year);
        info_row("Year", buf);
    }
    snprintf(buf, sizeof(buf), "%d", count);
    info_row("Tracks", buf);
    if (len)
    {
        fmt_length(buf, sizeof(buf), len);
        info_row("Length", buf);
    }
}

/* over the menu it came from, which it gives back as it was */
void info_open(const struct column *c, int k)
{
    scene_capture();
    info.n = info.top = 0;
    if (c->kind == K_ALBUMS)
        info_album(c, k);
    else if (c->kind == K_CHAPTERS)
        info_chapter(c, k);
    else
        info_track(c->items[k].file);
    ui.view = V_INFO;
    ui.info_np = ui.np_open;
    go(TK_VIEW_OPEN, "info open");
}

/* the rows scroll by whole rows until the last one is up, with a margin
   under it: the last step can be less than a row */
#define INFO_MARGIN 12
/* the gap under the header: rows scrolled up fade out across it */
#define INFO_FADE   12
#define INFO_Y0     (HDR_Y + font_h[F_SUB] + INFO_FADE)
static int info_max_off(void)
{
    return MAX(0, info.n * INFO_ROW + INFO_MARGIN - (LCD_HEIGHT - INFO_Y0));
}

static bool info_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    switch (base)
    {
        case BUTTON_MENU:
            if (!(b & BUTTON_REL) || menu_long)
                return false;       /* held: the quick screen */
            scene_capture();
            ui.view = V_NONE;
            go(TK_VIEW_CLOSE, "info close");
            return true;
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
            if (!(b & BUTTON_REL))
            {
                int top = clampi(info.top + (base == BUTTON_SCROLL_FWD ? 1 : -1), 0,
                                 (info_max_off() + INFO_ROW - 1) / INFO_ROW);
                if (top != info.top)
                    tick();
                info.top = top;
            }
            return true;
        case BUTTON_SELECT:
            return true;
    }
    /* PLAY, PREV and NEXT stay the playback's; over Up next, the info
       keeps the other keys but the quick screen's */
    return ui.np_open && base != BUTTON_PLAY && base != BUTTON_LEFT
           && base != BUTTON_RIGHT;
}

static void draw_info(int dx, int alpha)
{
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    unsigned fg = mix(C_BG, C_FG, alpha), muted = mix(C_BG, C_MUTED, alpha);
    heading(x0, W, info.title, info.name, alpha);
    /* the rows under the header only, a separator between two */
    int top = INFO_Y0 - INFO_FADE;
    use_clip(0, top, LCD_WIDTH, LCD_HEIGHT - top);
    int off = MIN(info.top * INFO_ROW, info_max_off());
    int i = MAX(0, off / INFO_ROW - 1), y = INFO_FADE + i * INFO_ROW - off;
    for (; i < info.n && y < LCD_HEIGHT - top; i++, y += INFO_ROW)
    {
        int lw = text_w(info.r[i].lab, F_SUB);
        text(x0, y + 4, info.r[i].lab, F_SUB, muted);
        const char *v = info.r[i].val;
        text_right(x0 + W, y + 2, fitted(v, fit_len(v, F_LIST, W - lw - 12)), F_LIST, fg);
        if (i + 1 < info.n)
            fill(x0, y + INFO_ROW - 2, W, 1, mix(C_BG, C_SEP, alpha));
    }
    use_full();
    /* scrolled: what went up fades into the ground across the gap */
    int xa = clampi(x0, 0, LCD_WIDTH), xb = clampi(x0 + W, 0, LCD_WIDTH);
    for (int j = 0; off && xb > xa && j < INFO_FADE; j++)
        veil(xa, top + j, xb - xa, 1, C_BG, 256 - 256 * j / INFO_FADE);
}

const struct view info_view = {
    .handle = info_handle,
    .draw = draw_info,
    .over = VO_NP,
};
