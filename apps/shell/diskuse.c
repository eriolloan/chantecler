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

/* The Storage screen: how much of the disk each kind of audio takes, and
   the walk that finds out. The file is named diskuse, not storage: a
   shell/storage.h would shadow the core's storage.h for every file in
   this directory. Its own state lives here; what opens it calls
   stor_enter, the rest goes through the table of views (stor_view): its
   buttons (stor_handle), its drawing (draw_storage), the walk a slice a
   pass (stor_pass) and whether it still animates (stor_fading). */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/diskuse.h"
#include "shell/widgets.h"
#include "mv.h"

/* ---------- Storage ---------- */
/* the disk by kind, as the original firmware showed it: the audio under
   /Podcasts, under /Audiobooks and anywhere else, walked a few ms a frame
   as the view opens (the dircache makes it quick); Other is the rest of
   what is used */
enum { SK_MUSIC, SK_PODCASTS, SK_BOOKS, SK_OTHER, SK_N };
static const char *const sk_name[SK_N] = { "Music", "Podcasts", "Audiobooks", "Other" };
#define STOR_DEPTH      8       /* deeper folders are left to Other */
#define T_STOR_FADE     300

static struct {
    unsigned long size_kib, free_kib;
    unsigned long kib[SK_N];            /* as shown; other: the rest */
    bool known;                         /* a walk has ended */
    unsigned long known_t0;             /* when, the kinds fade in */
    /* the walk */
    int depth;                          /* -1: not walking */
    DIR *d[STOR_DEPTH];
    short plen[STOR_DEPTH];
    signed char kind[STOR_DEPTH];       /* the kind a folder's audio is */
    unsigned long long bytes[SK_OTHER];
    char path[MAX_PATH];
} stor = { .depth = -1 };

static void stor_stop(void)
{
    for (; stor.depth >= 0; stor.depth--)
        closedir(stor.d[stor.depth]);
}

static void stor_done(void)
{
    unsigned long sum = 0, used = stor.size_kib - MIN(stor.free_kib, stor.size_kib);
    for (int k = 0; k < SK_OTHER; k++)
    {
        stor.kib[k] = (unsigned long)(stor.bytes[k] >> 10);
        sum += stor.kib[k];
    }
    stor.kib[SK_OTHER] = used > sum ? used - sum : 0;
    if (!stor.known)
        stor.known_t0 = NOW_US();
    stor.known = true;
}

/* the walk, for budget_us at most */
static void stor_step(unsigned long budget_us)
{
    unsigned long t0 = NOW_US();
    while (stor.depth >= 0 && NOW_US() - t0 < budget_us)
    {
        int dp = stor.depth;
        struct dirent *e = readdir(stor.d[dp]);
        if (!e)
        {
            closedir(stor.d[dp]);
            if (--stor.depth >= 0)
                stor.path[stor.plen[stor.depth]] = '\0';
            else
                stor_done();
            continue;
        }
        const char *name = e->d_name;
        if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2])))
            continue;
        struct dirinfo info = dir_get_info(stor.d[dp], e);
        if (!(info.attribute & ATTR_DIRECTORY))
        {
            if ((filetype_get_attr(name) & FILE_ATTR_MASK) == FILE_ATTR_AUDIO)
                stor.bytes[stor.kind[dp]] += info.size;
            continue;
        }
        size_t n = stor.plen[dp], l = strlen(name);
        if (dp + 1 >= STOR_DEPTH || n + l + 2 > sizeof(stor.path))
            continue;
        char *p = stor.path + n;
        if (n > 1)
            *p++ = '/';
        memcpy(p, name, l + 1);
        DIR *d = opendir(stor.path);
        if (!d)
        {
            stor.path[n] = '\0';
            continue;
        }
        stor.d[dp + 1] = d;
        stor.plen[dp + 1] = p + l - stor.path;
        stor.kind[dp + 1] = dp ? stor.kind[dp]
                          : !strcasecmp(name, "podcasts") ? SK_PODCASTS
                          : !strcasecmp(name, "audiobooks") ? SK_BOOKS : SK_MUSIC;
        stor.depth++;
    }
}

void stor_enter(void)
{
    scene_capture();
    sector_t size, free;
    volume_size(IF_MV(0,) &size, &free);
    stor.size_kib = size;
    stor.free_kib = free;
    /* walked again each time, what was known stays up meanwhile */
    stor_stop();
    memset(stor.bytes, 0, sizeof(stor.bytes));
    strcpy(stor.path, "/");
    stor.plen[0] = 1;
    stor.kind[0] = SK_MUSIC;
    stor.d[0] = opendir("/");
    stor.depth = stor.d[0] ? 0 : -1;
    ui.view = V_STORAGE;
    go(TK_VIEW_OPEN, "storage open");
}

static void stor_close(void)
{
    scene_capture();
    stor_stop();
    ui.view = V_NONE;
    go(TK_VIEW_CLOSE, "storage close");
}

/* nothing to set: a short MENU leaves, the rest is held off the list */
static bool stor_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    switch (base)
    {
        case BUTTON_MENU:
            if (!(b & BUTTON_REL) || menu_long)
                return false;       /* held: the quick screen */
            stor_close();
            return true;
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
        case BUTTON_SELECT:
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            return true;
    }
    return false;
}

/* the kinds' colours: Plat has hues of its own, two clear of the accent,
   the colorways their roles */
static void stor_colors(unsigned c[SK_N])
{
    c[SK_MUSIC] = C_ACCENT;
    c[SK_OTHER] = mix(C_BG, C_MUTED, 154);
    if (global_settings.shell_theme != TH_PLAT)
    {
        c[SK_PODCASTS] = C_FG;
        c[SK_BOOKS] = C_MUTED;
        return;
    }
    /* violet, orange, teal, pink; the accents each is too near */
    static const struct { unsigned light, dark; unsigned char near; } hue[] = {
        { LCD_RGBPACK(0x8e, 0x44, 0xd6), LCD_RGBPACK(0xa0, 0x66, 0xe8), 1 << 1 },
        { LCD_RGBPACK(0xe8, 0x86, 0x2a), LCD_RGBPACK(0xf0, 0x95, 0x3a), 1 << 3 | 1 << 4 },
        { LCD_RGBPACK(0x1a, 0x9e, 0x8f), LCD_RGBPACK(0x2b, 0xb3, 0xa3), 1 << 5 | 1 << 6 },
        { LCD_RGBPACK(0xe0, 0x45, 0x7b), LCD_RGBPACK(0xec, 0x5f, 0x90), 1 << 2 | 1 << 3 },
    };
    int acc = global_settings.shell_accent, k = SK_PODCASTS;
    for (unsigned i = 0; i < ARRAYLEN(hue) && k <= SK_BOOKS; i++)
        if (!(hue[i].near & (1 << acc)))
            c[k++] = pal.dark ? hue[i].dark : hue[i].light;
}

static void draw_storage(int dx, int alpha)
{
    /* the bar's place, height, gap, least width, by theme */
    static const struct { short y, h, gap, minw; } bars[3] = {
        { 96, 12, 2, 6 }, { 100, 14, 2, 6 }, { 90, 12, 3, 12 },
    };
    int th = clampi(global_settings.shell_theme, 0, 2);
    int by = bars[th].y, bh = bars[th].h, gap = bars[th].gap;
    int rad = met->radius ? bh / 2 : 0;
    char a[16], b[16], s[48];

    text_a(HOME_X + dx, TITLE_Y, "Storage", F_TITLE, C_FG, alpha);
    fmt_size(a, sizeof(a), stor.free_kib);
    fmt_size(b, sizeof(b), stor.size_kib);
    snprintf(s, sizeof(s), "%s free of %s", a, b);
    text_a(HOME_X + dx, HDR_Y, s, F_SUB, C_MUTED, alpha);

    unsigned col[SK_N];
    stor_colors(col);
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    unsigned long total = MAX(stor.size_kib, 1);
    unsigned free_c = mix(C_BG, C_FG, 23);
    /* until the walk ends, what is used in one piece */
    int used_w = (int)((unsigned long long)W * (total - MIN(stor.free_kib, total)) / total);
    int fa = !stor.known ? 0
           : clampi((int)((NOW_US() - stor.known_t0) / 1000) * 256 / T_STOR_FADE, 0, 256);
    if (fa < 256)
    {
        fill_r(x0, by, used_w - gap, bh, rad, col[SK_OTHER], alpha);
        fill_r(x0 + used_w, by, W - used_w, bh, rad, free_c, alpha);
    }
    if (!stor.known)
        return;

    /* the kinds there are, none narrower than its least width */
    int w[SK_N], x = x0, sum = 0, big = SK_MUSIC;
    for (int k = 0; k < SK_N; k++)
    {
        w[k] = !stor.kib[k] ? 0
             : MAX(bars[th].minw + gap, (int)((unsigned long long)W * stor.kib[k] / total));
        sum += w[k];
        if (w[k] > w[big])
            big = k;
    }
    /* the free space keeps its share, the biggest kind gives way */
    int room = W - (int)((unsigned long long)W * MIN(stor.free_kib, total) / total);
    if (sum > room)
        w[big] -= sum - room;
    int ka = alpha * fa / 256;
    for (int k = 0; k < SK_N; k++)
        if (w[k])
        {
            fill_r(x, by, w[k] - gap, bh, rad, col[k], ka);
            x += w[k];
        }
    if (x0 + W - x > gap)
        fill_r(x, by, x0 + W - x, bh, rad, free_c, ka);

    /* the legend, a row a kind there is */
    int y = by + bh + 16;
    for (int k = 0; k < SK_N; k++)
    {
        if (!stor.kib[k] && k != SK_OTHER)
            continue;
        fill_r(x0, y + 8, 10, 10, met->radius ? 5 : 0, col[k], ka);
        text(x0 + 18, y + 2, sk_name[k], F_LIST, mix(C_BG, C_FG, ka));
        fmt_size(a, sizeof(a), stor.kib[k]);
        text_right(x0 + W, y + 4, a, F_SUB, mix(C_BG, C_MUTED, ka));
        y += 26;
    }
}

/* the walk's slice from the main loop, under what covers the view too:
   a frame when it has just ended, no wait while it runs under the eyes */
static unsigned stor_pass(void)
{
    unsigned f = 0;
    if (stor.depth >= 0)
    {
        stor_step(8000);
        if (stor.depth < 0)
            f |= VS_DIRTY;
    }
    if (ui.view == V_STORAGE && stor.depth >= 0)
        f |= VS_BUSY;
    return f;
}

/* the kinds are fading in: the frame after this one still moves */
static bool stor_fading(unsigned long now)
{
    return stor.known && now - stor.known_t0 < T_STOR_FADE * 1000ul;
}

const struct view stor_view = {
    .handle = stor_handle,
    .draw = draw_storage,
    .moving = stor_fading,
    .step = stor_pass,
};
