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

/* The interface's drawing kit: themes, fonts, the framebuffer and the
   primitives every screen draws with. */

#include "plugin.h"
#include "shell/widgets.h"

/* ---------- themes ---------- */
struct pal pal;

/* the accents, the light variant's and the dark's: white text on either
   reads at 4.5:1 or more; the dark ones share one luminance */
static const struct { unsigned light, dark; } accents[] = {
    { LCD_RGBPACK(0x04, 0x4c, 0xc7), LCD_RGBPACK(0x27, 0x6b, 0xe5) },  /* blue */
    { LCD_RGBPACK(0x6a, 0x3f, 0xc8), LCD_RGBPACK(0x7c, 0x53, 0xed) },  /* purple */
    { LCD_RGBPACK(0xc2, 0x18, 0x5b), LCD_RGBPACK(0xd5, 0x24, 0x66) },  /* pink */
    { LCD_RGBPACK(0xc6, 0x28, 0x28), LCD_RGBPACK(0xda, 0x29, 0x1f) },  /* red */
    { LCD_RGBPACK(0xb8, 0x50, 0x00), LCD_RGBPACK(0xac, 0x5c, 0x16) },  /* orange */
    { LCD_RGBPACK(0x1b, 0x7a, 0x3d), LCD_RGBPACK(0x25, 0x81, 0x46) },  /* green */
    { LCD_RGBPACK(0x00, 0x73, 0x7a), LCD_RGBPACK(0x10, 0x7e, 0x82) },  /* teal */
    { LCD_RGBPACK(0x4a, 0x4a, 0x4a), LCD_RGBPACK(0x71, 0x71, 0x71) },  /* graphite */
};

/* a colorway: every role at once, light and dark, from the Penpot boards
   (OKLCH, Affiche's in contrast, Ludique's analogous); done is the toast's
   tick, the accent where it reads on the toast, else the screen's ground */
enum { CW_BG, CW_SURFACE, CW_SEP, CW_PASSIVE, CW_FG, CW_MUTED, CW_ACCENT,
       CW_ONSEL, CW_DONE, CW_ROLES };
struct colorway {
    unsigned c[2][CW_ROLES];
};
#define RGB LCD_RGBPACK
static const struct colorway cw_affiche[] = {
    { {  /* Blue & Pink */
        { RGB(0x1e, 0x3f, 0xbf), RGB(0x26, 0x4c, 0xd0), RGB(0x42, 0x69, 0xd6), RGB(0x42, 0x69, 0xd6), RGB(0xff, 0xf1, 0xd0), RGB(0xb2, 0xc6, 0xf2), RGB(0xff, 0x6b, 0x9a), RGB(0x10, 0x1d, 0x41), RGB(0x1e, 0x3f, 0xbf) },  /* light */
        { RGB(0x10, 0x1d, 0x41), RGB(0x18, 0x28, 0x53), RGB(0x24, 0x39, 0x71), RGB(0x26, 0x3e, 0x7c), RGB(0xff, 0xf1, 0xd0), RGB(0xa8, 0xb7, 0xd8), RGB(0xff, 0x6b, 0x9a), RGB(0x10, 0x1d, 0x41), RGB(0x10, 0x1d, 0x41) },  /* dark */
    } },
    { {  /* Red & Yellow */
        { RGB(0x9d, 0x00, 0x0d), RGB(0xb2, 0x00, 0x11), RGB(0xc3, 0x3b, 0x35), RGB(0xc3, 0x3b, 0x35), RGB(0xff, 0xf1, 0xd0), RGB(0xee, 0xb7, 0xaf), RGB(0xf5, 0xce, 0x00), RGB(0x3b, 0x0f, 0x0c), RGB(0x9d, 0x00, 0x0d) },
        { RGB(0x3b, 0x0f, 0x0c), RGB(0x4c, 0x18, 0x14), RGB(0x68, 0x23, 0x1e), RGB(0x72, 0x24, 0x20), RGB(0xff, 0xf1, 0xd0), RGB(0xd6, 0xac, 0xa6), RGB(0xf5, 0xce, 0x00), RGB(0x3b, 0x0f, 0x0c), RGB(0x3b, 0x0f, 0x0c) },
    } },
    { {  /* Green & Orange */
        { RGB(0x00, 0x63, 0x36), RGB(0x00, 0x70, 0x3e), RGB(0x00, 0x89, 0x4d), RGB(0x00, 0x89, 0x4d), RGB(0xff, 0xf1, 0xd0), RGB(0xa5, 0xd4, 0xb4), RGB(0xff, 0x8b, 0x26), RGB(0x00, 0x28, 0x12), RGB(0x00, 0x63, 0x36) },
        { RGB(0x00, 0x28, 0x12), RGB(0x00, 0x35, 0x1b), RGB(0x00, 0x4a, 0x27), RGB(0x00, 0x50, 0x2b), RGB(0xff, 0xf1, 0xd0), RGB(0x9f, 0xc1, 0xaa), RGB(0xff, 0x8b, 0x26), RGB(0x00, 0x28, 0x12), RGB(0x00, 0x28, 0x12) },
    } },
    { {  /* Violet & Lime */
        { RGB(0x66, 0x22, 0xad), RGB(0x73, 0x2f, 0xbe), RGB(0x83, 0x53, 0xc7), RGB(0x83, 0x53, 0xc7), RGB(0xff, 0xf1, 0xd0), RGB(0xcd, 0xbd, 0xec), RGB(0xb2, 0xe2, 0x47), RGB(0x25, 0x16, 0x3b), RGB(0x66, 0x22, 0xad) },
        { RGB(0x25, 0x16, 0x3b), RGB(0x32, 0x20, 0x4d), RGB(0x46, 0x2e, 0x69), RGB(0x4c, 0x31, 0x73), RGB(0xff, 0xf1, 0xd0), RGB(0xbc, 0xb1, 0xd3), RGB(0xb2, 0xe2, 0x47), RGB(0x25, 0x16, 0x3b), RGB(0x25, 0x16, 0x3b) },
    } },
    { {  /* Teal & Coral */
        { RGB(0x00, 0x5d, 0x69), RGB(0x00, 0x6a, 0x77), RGB(0x00, 0x81, 0x91), RGB(0x00, 0x81, 0x91), RGB(0xff, 0xf1, 0xd0), RGB(0x93, 0xd3, 0xde), RGB(0xff, 0x7f, 0x6d), RGB(0x00, 0x25, 0x2b), RGB(0x00, 0x5d, 0x69) },
        { RGB(0x00, 0x25, 0x2b), RGB(0x00, 0x32, 0x39), RGB(0x00, 0x46, 0x4f), RGB(0x00, 0x4c, 0x56), RGB(0xff, 0xf1, 0xd0), RGB(0x93, 0xc1, 0xc9), RGB(0xff, 0x7f, 0x6d), RGB(0x00, 0x25, 0x2b), RGB(0x00, 0x25, 0x2b) },
    } },
};
static const struct colorway cw_ludique[] = {
    { {  /* Honey */
        { RGB(0xff, 0xf3, 0xc5), RGB(0xf3, 0xd9, 0x74), RGB(0xea, 0xd6, 0x8a), RGB(0xea, 0xd6, 0x8a), RGB(0x2b, 0x21, 0x11), RGB(0x78, 0x6b, 0x3b), RGB(0xf1, 0xb3, 0x29), RGB(0x2a, 0x21, 0x11), RGB(0xf1, 0xb3, 0x29) },  /* light */
        { RGB(0x1f, 0x1a, 0x09), RGB(0x2d, 0x26, 0x0e), RGB(0x3d, 0x35, 0x15), RGB(0x4e, 0x42, 0x0d), RGB(0xfb, 0xf3, 0xd5), RGB(0xbb, 0xb1, 0x8e), RGB(0xf1, 0xb3, 0x29), RGB(0x2a, 0x21, 0x11), RGB(0x1f, 0x1a, 0x09) },  /* dark */
    } },
    { {  /* Peach */
        { RGB(0xff, 0xef, 0xe6), RGB(0xff, 0xcd, 0xb2), RGB(0xff, 0xc8, 0xab), RGB(0xff, 0xc8, 0xab), RGB(0x30, 0x1d, 0x19), RGB(0x8c, 0x5f, 0x46), RGB(0xff, 0xa4, 0x8a), RGB(0x30, 0x1e, 0x18), RGB(0xff, 0xa4, 0x8a) },
        { RGB(0x26, 0x16, 0x0e), RGB(0x36, 0x20, 0x14), RGB(0x4a, 0x2d, 0x1d), RGB(0x60, 0x36, 0x1e), RGB(0xff, 0xef, 0xe6), RGB(0xcc, 0xa9, 0x95), RGB(0xff, 0xa4, 0x8a), RGB(0x30, 0x1e, 0x18), RGB(0x26, 0x16, 0x0e) },
    } },
    { {  /* Mint */
        { RGB(0xdb, 0xfc, 0xec), RGB(0xa7, 0xeb, 0xcc), RGB(0xaf, 0xe4, 0xcb), RGB(0xaf, 0xe4, 0xcb), RGB(0x18, 0x27, 0x1a), RGB(0x42, 0x78, 0x61), RGB(0x71, 0xd7, 0x90), RGB(0x17, 0x27, 0x1b), RGB(0x71, 0xd7, 0x90) },
        { RGB(0x0c, 0x1f, 0x17), RGB(0x11, 0x2d, 0x21), RGB(0x19, 0x3d, 0x2f), RGB(0x13, 0x4e, 0x39), RGB(0xdb, 0xfc, 0xec), RGB(0x94, 0xbc, 0xa9), RGB(0x71, 0xd7, 0x90), RGB(0x17, 0x27, 0x1b), RGB(0x0c, 0x1f, 0x17) },
    } },
    { {  /* Lagoon */
        { RGB(0xe2, 0xf6, 0xff), RGB(0xa7, 0xe4, 0xfd), RGB(0xaf, 0xde, 0xf2), RGB(0xaf, 0xde, 0xf2), RGB(0x0f, 0x27, 0x2b), RGB(0x3a, 0x74, 0x89), RGB(0x49, 0xd2, 0xea), RGB(0x0f, 0x27, 0x2b), RGB(0x49, 0xd2, 0xea) },
        { RGB(0x09, 0x1d, 0x25), RGB(0x0d, 0x2a, 0x35), RGB(0x13, 0x3b, 0x49), RGB(0x05, 0x4a, 0x5e), RGB(0xe2, 0xf6, 0xff), RGB(0x8f, 0xb8, 0xc9), RGB(0x49, 0xd2, 0xea), RGB(0x0f, 0x27, 0x2b), RGB(0x09, 0x1d, 0x25) },
    } },
    { {  /* Lavender */
        { RGB(0xf4, 0xf0, 0xff), RGB(0xe0, 0xd0, 0xff), RGB(0xdc, 0xcd, 0xfb), RGB(0xdc, 0xcd, 0xfb), RGB(0x21, 0x21, 0x31), RGB(0x71, 0x62, 0x8e), RGB(0xa5, 0x9c, 0xfe), RGB(0x22, 0x21, 0x31), RGB(0xa5, 0x9c, 0xfe) },
        { RGB(0x1d, 0x17, 0x27), RGB(0x29, 0x22, 0x37), RGB(0x39, 0x2f, 0x4b), RGB(0x48, 0x39, 0x62), RGB(0xf4, 0xf0, 0xff), RGB(0xb6, 0xaa, 0xcd), RGB(0xa5, 0x9c, 0xfe), RGB(0x22, 0x21, 0x31), RGB(0x1d, 0x17, 0x27) },
    } },
};
#undef RGB

static const struct metrics theme_metrics[3] = {
    { 26, 32, 40, 46, 4, 56, false, 0, 4 },     /* Plat */
    { 26, 34, 40, 48, 0, 60, true, 0, 6 },      /* Affiche */
    { 28, 36, 42, 50, 1, 54, false, 14, 8 },    /* Ludique */
};
const struct metrics *met = &theme_metrics[0];

/* ---------- fonts ---------- */
static const char *const font_files[3][F_COUNT] = {
    {   /* Plat: Red Hat Display */
        FONT_DIR "/34-RedHatDisplay-Black.fnt",
        FONT_DIR "/20-RedHatDisplay-Bold.fnt",
        FONT_DIR "/16-RedHatDisplay-SemiBold.fnt",
        FONT_DIR "/16-RedHatDisplay-Bold.fnt",
        FONT_DIR "/14-RedHatDisplay-SemiBold.fnt",
        FONT_DIR "/12-RedHatDisplay-SemiBold.fnt",
        FONT_DIR "/18-RedHatDisplay-ExtraBold.fnt",     /* home: the selected entry */
        FONT_DIR "/13-RedHatDisplay-Medium.fnt",        /* lists: the second line */
    },
    {   /* Affiche: Archivo */
        FONT_DIR "/40-Archivo-Black.fnt",
        FONT_DIR "/20-Archivo-Black.fnt",
        FONT_DIR "/16-Archivo-Medium.fnt",
        FONT_DIR "/16-Archivo-Bold.fnt",
        FONT_DIR "/14-Archivo-Medium.fnt",
        FONT_DIR "/12-Archivo-Medium.fnt",
        FONT_DIR "/18-Archivo-Black.fnt",
        FONT_DIR "/13-Archivo-Medium.fnt",
    },
    {   /* Ludique: Fredoka */
        FONT_DIR "/28-Fredoka-SemiBold.fnt",
        FONT_DIR "/20-Fredoka-Bold.fnt",
        FONT_DIR "/16-Fredoka-SemiBold.fnt",
        FONT_DIR "/16-Fredoka-Bold.fnt",
        FONT_DIR "/14-Fredoka-Medium.fnt",
        FONT_DIR "/12-Fredoka-Medium.fnt",
        FONT_DIR "/18-Fredoka-Bold.fnt",
        FONT_DIR "/13-Fredoka-Medium.fnt",
    },
};
/* the full screens' titles: USB, charging, battery empty */
const char *const big_font_files[3] = {
    FONT_DIR "/28-RedHatDisplay-Black.fnt",
    FONT_DIR "/28-Archivo-Black.fnt",
    FONT_DIR "/28-Fredoka-SemiBold.fnt",
};
int fonts[F_COUNT];
int font_h[F_COUNT];
int font_theme = -1;     /* whose fonts are loaded */
int font_gen;            /* rows' measures are of this load's */
bool fonts_missing;

/* the theme's fonts, those of another one let go */
void load_fonts(void)
{
    int t = clampi(global_settings.shell_theme, 0, 2);
    if (t == font_theme && !fonts_missing)
        return;
    for (int i = 0; font_theme >= 0 && i < F_COUNT; i++)
        if (fonts[i] != FONT_UI)
            font_unload(fonts[i]);
    font_theme = t;
    font_gen++;
    met = &theme_metrics[t];
    fonts_missing = false;
    for (int i = 0; i < F_COUNT; i++)
    {
        fonts[i] = font_load(font_files[t][i]);
        if (fonts[i] < 0)
        {
            fonts[i] = FONT_UI;
            fonts_missing = true;
        }
        font_h[i] = font_get(fonts[i])->height;
    }
}

/* ---------- screen ---------- */
struct viewport vp_full, vp_clip;
fb_data *fb;
int fb_stride;
/* text drawn in the current frame: the longest single call, and all of it */
unsigned long text_max_us, text_sum_us;

/* the variant the settings ask for, auto's by the clock: true when the
   colours changed */
bool pal_apply(void)
{
    const struct user_settings *gs = &global_settings;
    bool dark = gs->shell_appearance == 1;
    if (gs->shell_appearance == 2)
    {
        struct tm *tm = get_time();
        int now = tm ? tm->tm_hour * 60 + tm->tm_min : 12 * 60;
        int d = gs->shell_dark_from, l = gs->shell_light_from;
        dark = d < l ? now >= d && now < l : d > l && (now >= d || now < l);
    }
    int a = clampi(gs->shell_accent, 0, (int)ARRAYLEN(accents) - 1);
    struct pal p;
    memset(&p, 0, sizeof(p));    /* the padding too: memcmp below */
    p.dark = dark;
    p.onsel = LCD_RGBPACK(0xff, 0xff, 0xff);
    const struct colorway *cw =
          gs->shell_theme == TH_AFFICHE
        ? &cw_affiche[clampi(gs->shell_affiche_cw, 0, (int)ARRAYLEN(cw_affiche) - 1)]
        : gs->shell_theme == TH_LUDIQUE
        ? &cw_ludique[clampi(gs->shell_ludique_cw, 0, (int)ARRAYLEN(cw_ludique) - 1)]
        : NULL;
    if (cw)
    {
        const unsigned *c = cw->c[dark];
        p.bg = c[CW_BG];
        p.surface = c[CW_SURFACE];
        p.sep = c[CW_SEP];
        p.passive = c[CW_PASSIVE];
        p.fg = c[CW_FG];
        p.muted = c[CW_MUTED];
        p.accent = c[CW_ACCENT];
        p.onsel = c[CW_ONSEL];
        /* Ludique's light accents are pastel on pastel: 2:1 at best */
        p.line = gs->shell_theme == TH_LUDIQUE && !dark ? p.muted : p.accent;
        p.track = p.sep;
        /* the toast the screen's text, its text the screen's ground */
        p.toast = p.fg;
        p.toast_fg = p.bg;
        p.toast_dim = mix(p.toast, p.toast_fg, 158);
        p.toast_track = mix(p.toast, p.toast_fg, 64);
        p.toast_done = c[CW_DONE];
        p.toast_tick = p.toast;     /* cut out of the disc */
        p.toast_info = p.toast_dim;
        bool light_toast = RGB_UNPACK_GREEN(p.toast) > 128;
        p.toast_warn = light_toast ? LCD_RGBPACK(0xb8, 0x6e, 0x00) : LCD_RGBPACK(0xff, 0xb0, 0x20);
        p.toast_error = light_toast ? LCD_RGBPACK(0xd3, 0x2f, 0x2f) : LCD_RGBPACK(0xff, 0x5c, 0x5c);
    }
    else if (dark)
    {
        p.bg = LCD_RGBPACK(0x12, 0x12, 0x12);
        p.fg = LCD_RGBPACK(0xff, 0xff, 0xff);
        p.muted = LCD_RGBPACK(0xa3, 0xa3, 0xa3);
        p.surface = LCD_RGBPACK(0x1f, 0x1f, 0x1f);
        p.sep = LCD_RGBPACK(0x33, 0x33, 0x33);
        p.track = LCD_RGBPACK(0x4d, 0x4d, 0x4d);
        p.accent = accents[a].dark;
        p.passive = mix(p.bg, p.accent, 77);
        p.toast = LCD_RGBPACK(0xf2, 0xf2, 0xf2);
        p.toast_fg = LCD_RGBPACK(0x12, 0x12, 0x12);
        p.toast_tick = p.toast_fg;
        p.toast_dim = LCD_RGBPACK(0x5c, 0x5c, 0x5c);
        p.toast_track = LCD_RGBPACK(0xc4, 0xc4, 0xc4);
        p.toast_done = accents[a].light;
        p.toast_info = LCD_RGBPACK(0x6b, 0x6b, 0x6b);
        p.toast_warn = LCD_RGBPACK(0xb8, 0x6e, 0x00);
        p.toast_error = LCD_RGBPACK(0xd3, 0x2f, 0x2f);
    }
    else
    {
        p.bg = LCD_RGBPACK(0xff, 0xff, 0xff);
        p.fg = LCD_RGBPACK(0x00, 0x00, 0x00);
        p.muted = LCD_RGBPACK(0x5c, 0x5c, 0x5c);
        p.surface = LCD_RGBPACK(0xf2, 0xf2, 0xf2);
        p.sep = LCD_RGBPACK(0xd6, 0xd6, 0xd6);
        p.track = LCD_RGBPACK(0xc4, 0xc4, 0xc4);
        p.accent = accents[a].light;
        p.passive = mix(p.bg, p.accent, 72);
        p.toast = LCD_RGBPACK(0x1a, 0x1a, 0x1a);
        p.toast_fg = LCD_RGBPACK(0xff, 0xff, 0xff);
        p.toast_tick = p.toast_fg;
        p.toast_dim = LCD_RGBPACK(0xa3, 0xa3, 0xa3);
        p.toast_track = LCD_RGBPACK(0x4d, 0x4d, 0x4d);
        p.toast_done = accents[a].dark;
        p.toast_info = LCD_RGBPACK(0x8f, 0x8f, 0x8f);
        p.toast_warn = LCD_RGBPACK(0xff, 0xb0, 0x20);
        p.toast_error = LCD_RGBPACK(0xff, 0x5c, 0x5c);
    }
    if (!cw)
        p.line = p.accent;
    if (!memcmp(&p, &pal, sizeof(p)))
        return false;
    pal = p;
    return true;
}

void fill(int x, int y, int w, int h, unsigned c)
{
    if (w <= 0 || h <= 0)
        return;
    lcd_set_foreground(c);
    lcd_fillrect(x, y, w, h);
}

/* captions in capitals where the theme wants them: ASCII and Latin-1's
   letters, each the same length in UTF-8 */
static const char *capped(const char *s, int f, char *buf, size_t size)
{
    if (f != F_CAP || !met->caps)
        return s;
    size_t i = 0;
    for (; s[i] && i < size - 1; i++)
    {
        unsigned char ch = s[i];
        if (ch >= 'a' && ch <= 'z')
            ch -= 'a' - 'A';
        else if (i > 0 && (unsigned char)s[i - 1] == 0xc3 && ch >= 0xa0 && ch <= 0xbe
                 && ch != 0xb7)
            ch -= 0x20;     /* à..þ but ÷ */
        buf[i] = ch;
    }
    buf[i] = '\0';
    return buf;
}

int text_w(const char *s, int f)
{
    char buf[128];
    int w, h;
    s = capped(s, f, buf, sizeof(buf));
    font_getstringsize((const unsigned char *)s, &w, &h, fonts[f]);
    return w;
}

void text(int x, int y, const char *s, int f, unsigned c)
{
    char buf[128];
    unsigned long t0 = NOW_US();
    s = capped(s, f, buf, sizeof(buf));
    screen_helper_setfont(fonts[f]);
    lcd_set_foreground(c);
    lcd_putsxy(x, y, (const unsigned char *)s);
    unsigned long dt = NOW_US() - t0;
    text_sum_us += dt;
    if (dt > text_max_us)
        text_max_us = dt;
}

void text_right(int xr, int y, const char *s, int f, unsigned c)
{
    text(xr - text_w(s, f), y, s, f, c);
}

/* a row's cached measure, of the fonts loaded now */
#define FIT_KEY(k) ((k) + (font_gen & 31) * 1024)

/* the longest prefix of s that fits maxw, "..." appended when cut;
   returns the prefix length (-1: the whole string fits) */
int fit_len(const char *s, int f, int maxw)
{
    static char tmp[256];
    if (text_w(s, f) <= maxw)
        return -1;
    int lo = 0, hi = MIN((int)strlen(s), (int)sizeof(tmp) - 4);
    while (lo < hi)     /* largest n with width(s[0..n] + "...") <= maxw */
    {
        int n = (lo + hi + 1) / 2;
        memcpy(tmp, s, n);
        strlcpy(tmp + n, "...", 4);
        if (text_w(tmp, f) <= maxw)
            lo = n;
        else
            hi = n - 1;
    }
    while (lo > 0 && s[lo - 1] == ' ')
        lo--;
    return lo;
}

const char *fitted(const char *s, int len)
{
    static char out[256];
    if (len < 0)
        return s;
    len = MIN(len, (int)sizeof(out) - 4);
    memcpy(out, s, len);
    strlcpy(out + len, "...", 4);
    return out;
}

/* the clip in screen coordinates, for what is drawn straight into the
   framebuffer */
int bl_x0, bl_y0, bl_x1 = LCD_WIDTH, bl_y1 = LCD_HEIGHT;
int clip_x, clip_y;      /* the viewport's origin on the screen */

void use_full(void)
{
    lcd_set_viewport(&vp_full);
    lcd_set_drawmode(DRMODE_FG);
    clip_x = clip_y = 0;
    bl_x0 = bl_y0 = 0;
    bl_x1 = LCD_WIDTH;
    bl_y1 = LCD_HEIGHT;
}

/* clip to a rectangle: drawing coordinates become relative to it */
void use_clip(int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    vp_clip.x = x; vp_clip.y = y;
    vp_clip.width = clampi(w, 1, LCD_WIDTH - x);
    vp_clip.height = clampi(h, 1, LCD_HEIGHT - y);
    clip_x = x; clip_y = y;
    bl_x0 = x;
    bl_y0 = y;
    bl_x1 = x + vp_clip.width;
    bl_y1 = y + vp_clip.height;
    lcd_set_viewport(&vp_clip);
    lcd_set_drawmode(DRMODE_FG);
}

/* darken rows [y0, y1) towards black, k 0..32 = kept fraction / 32 */
void darken(int y0, int y1, unsigned k)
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

/* background -> transparent band: the first solid rows from y0 are wholly
   bg, the ramp runs over the rest, y0+h untouched */
void fade_band(int x0, int x1, int y0, int h, int solid)
{
    uint32_t b = spread(C_BG);
    x0 = clampi(x0, 0, LCD_WIDTH);
    x1 = clampi(x1, 0, LCD_WIDTH);
    solid = clampi(solid, 0, h - 1);
    for (int r = 0; r < h; r++)
    {
        int y = y0 + r;
        if (y < 0 || y >= LCD_HEIGHT)
            continue;
        /* kept fraction of the content */
        uint32_t a = r < solid ? 0 : 32 * (r - solid) / (h - solid);
        fb_data *d = fb + y * fb_stride;
        for (int x = x0; x < x1; x++)
        {
            uint32_t p = spread(d[x]);
            uint32_t o = ((((p - b) * a) >> 5) + b) & M_GRB;
            d[x] = (fb_data)(o | (o >> 16));
        }
    }
}

/* ---------- blits ---------- */
/* straight into the framebuffer, clipped to the current viewport */
void blit(const fb_data *src, int sstride, int x, int y, int w, int h, int alpha)
{
    int sx = 0, sy = 0;
    if (x < bl_x0) { sx = bl_x0 - x; w -= sx; x = bl_x0; }
    if (y < bl_y0) { sy = bl_y0 - y; h -= sy; y = bl_y0; }
    w = MIN(w, bl_x1 - x);
    h = MIN(h, bl_y1 - y);
    unsigned a = alpha * 32 / 256;
    if (w <= 0 || h <= 0 || !a)
        return;
    for (int r = 0; r < h; r++)
    {
        fb_data *d = fb + (y + r) * fb_stride + x;
        const fb_data *s = src + (sy + r) * sstride + sx;
        if (a >= 32)
            memcpy(d, s, w * sizeof(fb_data));
        else
            for (int i = 0; i < w; i++)
                put_px(d + i, spread(s[i]), a);
    }
}

/* fill() at an opacity, 0..256 */
void fill_a(int x, int y, int w, int h, unsigned c, int alpha)
{
    unsigned a = alpha * 32 / 256;
    if (a >= 32)
    {
        fill(x, y, w, h, c);
        return;
    }
    x += clip_x;
    y += clip_y;
    int x1 = MIN(x + w, bl_x1), y1 = MIN(y + h, bl_y1);
    x = MAX(x, bl_x0);
    y = MAX(y, bl_y0);
    if (!a || x >= x1 || y >= y1)
        return;
    uint32_t sp = spread(c);
    for (int r = y; r < y1; r++)
    {
        fb_data *d = fb + r * fb_stride;
        for (int i = x; i < x1; i++)
            put_px(d + i, sp, a);
    }
}

/* ---------- text at any size ---------- */
/* Text on the move between two sizes: the string's glyphs, from a 4-bit
   anti-aliased font, laid into an 8-bit coverage mask, then sampled
   bilinearly at 1/256 px and drawn in one ink. A label grows into a title
   by shrinking the title's own glyphs, not by blowing up the label's; text
   at rest is always drawn by the font itself. */
#define MASK_W      320
#define MASK_H      40
#define MASK_S      (MASK_W + 2)        /* a blank pixel all around */
static unsigned char tmask[MASK_S * (MASK_H + 2)];
static int tmask_w, tmask_h, tmask_f = -1;
static char tmask_s[64];

/* a glyph's pixel (c, r), w px wide: how much of it the ink covers, 0..255 */
static inline int glyph_cov(const struct font *pf, const unsigned char *bits,
                            int w, int r, int c)
{
    /* 4 bits a pixel, rows run on, low nibble first; the value is how much
       of the background shows through */
    if (pf->depth)
    {
        int i = r * w + c;
        return (15 - ((bits[i >> 1] >> ((i & 1) << 2)) & 15)) * 17;
    }
    /* 1 bit: a byte holds 8 rows of a column */
    return (bits[(r >> 3) * w + c] >> (r & 7) & 1) ? 255 : 0;
}

static void text_mask(const char *s, int f)
{
    if (f == tmask_f && !strcmp(s, tmask_s))
        return;
    struct font *pf = font_get(fonts[f]);
    int h = MIN(pf->height, MASK_H), x = 0;
    memset(tmask, 0, sizeof(tmask));
    for (const unsigned char *p = (const unsigned char *)s; *p; )
    {
        ucschar_t ch;
        p = utf8decode(p, &ch);
        int w = font_get_width(pf, ch);
        if (x + w > MASK_W)
            break;
        const unsigned char *bits = font_get_bits(pf, ch);
        unsigned char *d = tmask + MASK_S + 1 + x;
        for (int r = 0; r < h; r++, d += MASK_S)
            for (int c = 0; c < w; c++)
                d[c] = glyph_cov(pf, bits, w, r, c);
        x += w;
    }
    tmask_w = x;
    tmask_h = h;
    tmask_f = f;
    strlcpy(tmask_s, s, sizeof(tmask_s));
}

/* s in font f, its top left at (x8, y8) in 1/256 px, kx / 256 and ky / 256
   screen pixels per font pixel across and down, in ink c, alpha 0..256 */
void text_scaled(const char *s, int f, int x8, int y8, int kx, int ky,
                        unsigned c, int alpha)
{
    if (alpha <= 0 || kx <= 0 || ky <= 0)
        return;
    unsigned long t0 = NOW_US();
    text_mask(s, f);
    int x0 = MAX(x8 >> 8, bl_x0), x1 = MIN((x8 + tmask_w * kx + 255) >> 8, bl_x1);
    int y0 = MAX(y8 >> 8, bl_y0), y1 = MIN((y8 + tmask_h * ky + 255) >> 8, bl_y1);
    /* font px per screen px, 16.16 */
    int32_t inv = (int32_t)((1L << 24) / kx), invy = (int32_t)((1L << 24) / ky);
    uint32_t sp = spread(c);
    for (int y = y0; y < y1; y++)
    {
        /* pixel centres to sample positions, half a pixel back for the taps */
        int32_t v = (int32_t)(((int64_t)(y * 256 + 128 - y8) * invy) >> 8) - 32768;
        int sy = clampi(v >> 16, -1, tmask_h - 1), fy = (v >> 8) & 255;
        const unsigned char *r0 = tmask + (sy + 1) * MASK_S + 1, *r1 = r0 + MASK_S;
        fb_data *d = fb + y * fb_stride;
        int32_t u = (int32_t)(((int64_t)(x0 * 256 + 128 - x8) * inv) >> 8) - 32768;
        for (int x = x0; x < x1; x++, u += inv)
        {
            int sx = clampi(u >> 16, -1, tmask_w - 1), fx = (u >> 8) & 255;
            int t = r0[sx] * (256 - fx) + r0[sx + 1] * fx;
            int b = r1[sx] * (256 - fx) + r1[sx + 1] * fx;
            int m = (t * (256 - fy) + b * fy) >> 16;        /* 0..255 */
            if (m)
                put_px(d + x, sp, (unsigned)((m + (m >> 7)) * alpha) >> 11);
        }
    }
    text_sum_us += NOW_US() - t0;
}

void heading(int x, int w, const char *title, const char *sub, int alpha)
{
    text_a(x, TITLE_Y, title, F_TITLE, C_FG, alpha);
    if (sub)
        text_a(x, HDR_Y, fitted(sub, fit_len(sub, F_SUB, w)), F_SUB, C_MUTED, alpha);
}

/* text() at an opacity, 0..256: what is under the glyphs shows through
   them, where an ink mixed towards C_BG would paint over it */
void text_a(int x, int y, const char *s, int f, unsigned c, int alpha)
{
    if (alpha >= 256)
    {
        text(x, y, s, f, c);
        return;
    }
    if (alpha <= 0)
        return;
    char buf[128];
    unsigned long t0 = NOW_US();
    s = capped(s, f, buf, sizeof(buf));
    struct font *pf = font_get(fonts[f]);
    uint32_t sp = spread(c);
    x += clip_x;
    y += clip_y;
    int y0 = MAX(y, bl_y0), y1 = MIN(y + (int)pf->height, bl_y1);
    for (const unsigned char *p = (const unsigned char *)s; *p && x < bl_x1; )
    {
        ucschar_t ch;
        p = utf8decode(p, &ch);
        int w = font_get_width(pf, ch);
        int i0 = MAX(x, bl_x0), i1 = MIN(x + w, bl_x1);
        if (i0 < i1 && y0 < y1)
        {
            const unsigned char *bits = font_get_bits(pf, ch);
            for (int r = y0; r < y1; r++)
            {
                fb_data *d = fb + r * fb_stride;
                for (int i = i0; i < i1; i++)
                {
                    int m = glyph_cov(pf, bits, w, r - y, i - x);
                    if (m)
                        put_px(d + i, sp, (unsigned)((m + (m >> 7)) * alpha) >> 11);
                }
            }
        }
        x += w;
    }
    text_sum_us += NOW_US() - t0;
}

/* s on its way from font fa (q 0) to font fb (q 256): both drawn in the
   same box, its width and height those of either end blended, so the two
   words lie on each other; xf 0..256 is how much of fb shows */
void text_morph(const char *s, int fa, int fb, int x8, int y8, int q, int xf,
                       unsigned c, int alpha)
{
    int wa = MAX(1, text_w(s, fa)), wb = MAX(1, text_w(s, fb));
    int ha = font_h[fa], hb = font_h[fb];
    int w8 = wa * 256 + (wb - wa) * q, h8 = ha * 256 + (hb - ha) * q;
    text_scaled(s, fa, x8, y8, w8 / wa, h8 / ha, c, alpha * (256 - xf) / 256);
    text_scaled(s, fb, x8, y8, w8 / wb, h8 / hb, c, alpha * xf / 256);
}

/* ---------- drawing: rounded shapes ---------- */
/* a corner's pixels, (0, 0) the outermost: how much of each the arc
   covers, 0..32, sampled 4 x 4 */
static unsigned char corner_cov[CORNER_MAX][CORNER_MAX];
static int corner_r = -1;
static void corner_prep(int r)
{
    if (r == corner_r)
        return;
    corner_r = r;
    int c = 8 * r, rr = c * c;
    for (int j = 0; j < r; j++)
        for (int i = 0; i < r; i++)
        {
            int n = 0;
            for (int sy = 0; sy < 4; sy++)
                for (int sx = 0; sx < 4; sx++)
                {
                    int dx = 8 * i + 1 + 2 * sx - c, dy = 8 * j + 1 + 2 * sy - c;
                    n += dx * dx + dy * dy <= rr;
                }
            corner_cov[j][i] = n * 2;
        }
}

/* the four corners' pixels, each painted c at its share of alpha: in
   (the arc's coverage) or out (what the arc leaves) */
static void corners(int x, int y, int w, int h, int r, unsigned c, int alpha, bool in)
{
    corner_prep(r);
    for (int j = 0; j < r; j++)
        for (int i = 0; i < r; i++)
        {
            int k = in ? corner_cov[j][i] : 32 - corner_cov[j][i];
            if (!k)
                continue;
            int a = alpha * k / 32;
            fill_a(x + i, y + j, 1, 1, c, a);
            fill_a(x + w - 1 - i, y + j, 1, 1, c, a);
            fill_a(x + i, y + h - 1 - j, 1, 1, c, a);
            fill_a(x + w - 1 - i, y + h - 1 - j, 1, 1, c, a);
        }
}

/* fill_a() with its corners rounded r px */
void fill_r(int x, int y, int w, int h, int r, unsigned c, int alpha)
{
    r = MIN(MIN(r, w / 2), MIN(h / 2, CORNER_MAX));
    if (r <= 0)
    {
        fill_a(x, y, w, h, c, alpha);
        return;
    }
    fill_a(x, y + r, w, h - 2 * r, c, alpha);
    fill_a(x + r, y, w - 2 * r, r, c, alpha);
    fill_a(x + r, y + h - r, w - 2 * r, r, c, alpha);
    corners(x, y, w, h, r, c, alpha, true);
}

/* what is drawn in the rectangle, its corners rounded r px against bg */
void round_out(int x, int y, int w, int h, int r, unsigned bg)
{
    r = MIN(MIN(r, w / 2), MIN(h / 2, CORNER_MAX));
    if (r > 0)
        corners(x, y, w, h, r, bg, 256, false);
}

/* ---------- drawing: widgets ---------- */
void w_slide(int x, int y, int w, int frac, bool on, bool ed, int al)
{
    int th = ed ? 6 : 4, h = ed ? 18 : 14;
    int ty = y + (h - th) / 2, fw = w * frac / 256, tw = ed ? 6 : 4;
    int r = met->radius ? th / 2 : 0;
    fill_r(x, ty, w, th, r, on ? mix(C_SEL, C_ONSEL, 90) : C_SURFACE, al);
    fill_r(x, ty, fw, th, r, on ? C_ONSEL : C_ACCENT, al);
    fill_r(x + MIN(fw, w - tw), y, tw, h, met->radius ? tw / 2 : 0,
           on ? C_ONSEL : C_FG, al);
}

void draw_switch(int x, int y, bool val, bool on, int al)
{
    unsigned ink = on ? C_ONSEL : C_FG;
    if (val)
    {
        fill_a(x, y, 28, 14, on ? C_ONSEL : C_ACCENT, al);
        /* the knob is a hole in the switch, so it takes the colour
           behind it: the selection's where the row is selected, the
           page's otherwise */
        fill_a(x + 16, y + 2, 10, 10, on ? C_SEL : C_BG, al);
    }
    else
    {
        fill_a(x, y, 28, 1, ink, al);
        fill_a(x, y + 13, 28, 1, ink, al);
        fill_a(x, y + 1, 1, 12, ink, al);
        fill_a(x + 27, y + 1, 1, 12, ink, al);
        fill_a(x + 2, y + 2, 10, 10, ink, al);
    }
}

/* ---------- drawing: ratings ---------- */
/* a star, 11 px wide, row by row; the left half lit up to lit_w px */
static const unsigned short star_rows[10] = {
    0x020, 0x070, 0x070, 0x7ff, 0x3fe, 0x1fc, 0x1fc, 0x3de, 0x38e, 0x603,
};

/* a star, its left half lit up to lit_w px */
static void draw_star(int x, int y, int lit_w, unsigned on, unsigned off)
{
    for (int r = 0; r < 10; r++)
        for (int i = 0; i < STAR_W; i++)
            if (star_rows[r] >> (STAR_W - 1 - i) & 1)
                fill(x + i, y + r, 1, 1, i < lit_w ? on : off);
}

/* five stars for a rating 0..10, a half star a step */
void draw_stars(int x, int y, int v, unsigned on, unsigned off)
{
    for (int s = 0; s < 5; s++)
    {
        int lit = v >= 2 * s + 2 ? STAR_W : v == 2 * s + 1 ? STAR_W / 2 + 1 : 0;
        draw_star(x + s * STAR_STEP, y, lit, on, off);
    }
}

/* ---------- drawing: masks and veils ---------- */
/* a coverage mask painted in c, vis 0..256, cut to the screen */
void paint_mask(int x, int y, int w, int h, const unsigned char *m,
                       unsigned c, int vis)
{
    int i0 = MAX(0, -x), i1 = MIN(w, LCD_WIDTH - x);
    for (int j = 0; j < h; j++, m += w)
    {
        if ((unsigned)(y + j) >= LCD_HEIGHT)
            continue;
        fb_data *d = fb + (y + j) * fb_stride + x;
        for (int i = i0; i < i1; i++)
            if (m[i])
                d[i] = mix(d[i], c, (m[i] + (m[i] >> 7)) * vis >> 8);
    }
}

/* c over a rectangle at vis 0..256 */
void veil(int x, int y, int w, int h, unsigned c, int vis)
{
    if (vis >= 256)
    {
        fill(x, y, w, h, c);
        return;
    }
    uint32_t s = spread(c), a = vis >> 3;
    for (int j = clampi(y, 0, LCD_HEIGHT); j < clampi(y + h, 0, LCD_HEIGHT); j++)
    {
        fb_data *d = fb + j * fb_stride;
        for (int i = x; i < x + w; i++)
        {
            uint32_t p = spread(d[i]);
            uint32_t o = ((((s - p) * a) >> 5) + p) & M_GRB;
            d[i] = (fb_data)(o | (o >> 16));
        }
    }
}

/* ---------- tweens: ease-out from where it is to where it goes ---------- */
int tw_at(const struct tween *t, unsigned long now)
{
    int ms = (int)((now - t->t0) / 1000);
    return ms >= t->dur ? t->to : lerp(t->from, t->to, ease(ms * 256 / t->dur));
}
void tw_go(struct tween *t, int to, unsigned long now, int dur)
{
    t->from = tw_at(t, now);
    t->to = to;
    t->t0 = now;
    t->dur = dur;
}
void tw_set(struct tween *t, int v) { t->from = t->to = v; t->dur = 1; t->t0 = 0; }
bool tw_moving(const struct tween *t, unsigned long now)
{
    return (int)((now - t->t0) / 1000) < t->dur;
}
int tw_lin(const struct tween *t, unsigned long now)
{
    int ms = (int)((now - t->t0) / 1000);
    return ms >= t->dur ? t->to : lerp(t->from, t->to, ms * 256 / t->dur);
}
void tw_run(struct tween *t, int from, int to, unsigned long now, int dur_full)
{
    t->from = from;
    t->to = to;
    t->t0 = now;
    t->dur = MAX(1, (to > from ? to - from : from - to) * dur_full / 256);
}

void w_seg(int x, int y, int w, const char *const *lab, int n, int at, int sel,
           int act, int alpha)
{
    int cw = w / n;
    fill_r(x, y, cw * n, SEG_H, met->radius, C_SURFACE, alpha);
    fill_r(x + cw * at / 256, y, cw, SEG_H, met->radius, mix(C_MUTED, C_ACCENT, act),
           alpha);
    for (int k = 0; k < n; k++)
        text_a(x + k * cw + (cw - text_w(lab[k], F_LIST)) / 2,
               y + (SEG_H - font_h[F_LIST]) / 2, lab[k], F_LIST,
               k == sel ? mix(C_FG, C_ONSEL, act) : C_FG, alpha);
}

bool env_at(const struct envelope *e, unsigned long now, int *in, int *vis)
{
    long ms = (long)((now - e->t0) / 1000);
    if (ms < e->in)
    {
        *in = *vis = ease((int)(ms * 256 / e->in));
        return true;
    }
    *in = 256;
    ms -= e->in + e->hold;
    *vis = ms <= 0 ? 256 : clampi(256 - (int)(ms * 256 / e->out), 0, 256);
    return *vis > 0;
}
bool env_moving(const struct envelope *e, unsigned long now)
{
    long ms = (long)((now - e->t0) / 1000);
    return ms < e->in || ms >= e->in + e->hold;
}
long env_due(const struct envelope *e, unsigned long now)
{
    return e->in + e->hold - (long)((now - e->t0) / 1000);
}

/* ---------- the frame's clock ---------- */
unsigned long now_us;

/* ---------- text over two lines ---------- */
void wrap2(const char *s, int f, int w, char l[2][64], int *lines, int *rest)
{
    char tmp[64];
    int dummy;
    if (!rest)
        rest = &dummy;
    *rest = -1;
    strlcpy(tmp, s, sizeof(tmp));
    *lines = tmp[0] ? 1 : 0;
    l[1][0] = '\0';
    if (text_w(tmp, f) <= w)
    {
        strlcpy(l[0], tmp, 64);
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
        strlcpy(l[0], fitted(tmp, fit_len(tmp, f, w)), 64);
        *rest = 0;
        return;
    }
    tmp[cut] = '\0';
    strlcpy(l[0], tmp, 64);
    const char *r = tmp + cut + 1;
    int n = fit_len(r, f, w);
    strlcpy(l[1], fitted(r, n), 64);
    if (n >= 0)
        *rest = cut + 1;
    *lines = 2;
}

/* ---------- bars ---------- */
#define T_SLIDE      1400   /* ms, an unknown wait's segment across its bar */

void w_bar(int x, int y, int w, int h, int r, long done, long all,
           unsigned track, unsigned on)
{
    fill_r(x, y, w, h, r, track, 256);
    if (done != BAR_UNKNOWN)
    {
        int f = all > 0 ? (int)((int64_t)w * done / all) : 0;
        fill_r(x, y, clampi(f, 0, w), h, r, on, 256);
        return;
    }
    int seg = w / 4, ms = (int)((NOW_US() / 1000) % T_SLIDE);
    int a = -seg + (w + seg) * ms / T_SLIDE;
    int sl = MAX(a, 0), sr = MIN(a + seg, w);
    fill_r(x + sl, y, sr - sl, h, r, on, 256);
}

/* ---------- toasts ---------- */
#define TOAST_H1     40     /* one line */
#define TOAST_ICON_X 12     /* in the toast */
#define TOAST_TEXT_X 42
#define TOAST_TEXT_W (LCD_WIDTH - 2 * TOAST_M - TOAST_TEXT_X - 12)
#define T_TOAST_IN   180
#define T_TOAST_OUT  150
static const short toast_hold[] = { 1500, 2000, 3000, 3000, 2000 };  /* by kind */

#include "shell/toast_art.h"

int toast_h(const struct toast *t)
{
    return t->detail[0] ? TOAST_H2 : TOAST_H1;
}

void toast_draw(const struct toast *t, int dy, int vis)
{
    static const unsigned char *const shape[4] = {
        art_done_shape, art_info_shape, art_warn_shape, art_error_shape };
    static const unsigned char *const glyph[4] = {
        art_done_glyph, art_info_glyph, art_warn_glyph, art_error_glyph };
    const unsigned tint[4] = {
        C_TOAST_DONE, C_TOAST_INFO, C_TOAST_WARN, C_TOAST_ERROR };
    int h = toast_h(t);
    int x = TOAST_M, y = LCD_HEIGHT - TOAST_M - h + dy;
    int w = LCD_WIDTH - 2 * TOAST_M;
    use_full();
    vis = group_begin(y, h, vis);
    if (met->radius)
        fill_r(x, y, w, h, met->radius, C_TOAST, vis);
    else
        veil(x, y, w, h, C_TOAST, vis);
    /* drawn whole, then shown at vis over what is under it; the glyphs'
       cut-outs are the toast's own colour */
    unsigned under = mix(C_BG, C_TOAST, vis);
    int iy = y + (h - ART_INFO_SHAPE_H) / 2;
    int ix = x + TOAST_ICON_X;
    int k = t->kind == TK_WAIT ? TK_INFO : t->kind;
    if (t->icon == TI_PHONES)
        paint_mask(ix, iy, ART_PHONES_W, ART_PHONES_H, art_phones, C_TOAST_FG, vis);
    else if (t->icon == TI_BATTERY)
        paint_mask(ix, iy, ART_BATTERY_W, ART_BATTERY_H, art_battery, tint[k], vis);
    else if (t->icon == TI_CHARGING)
        paint_mask(ix, iy, ART_CHARGING_W, ART_CHARGING_H, art_charging, C_TOAST_FG, vis);
    else
    {
        paint_mask(ix, iy, ART_INFO_SHAPE_W, ART_INFO_SHAPE_H, shape[k], tint[k], vis);
        paint_mask(ix, iy, ART_INFO_GLYPH_W, ART_INFO_GLYPH_H, glyph[k],
                   k == TK_DONE ? C_TOAST_TICK : under, vis);
    }
    int tx = x + TOAST_TEXT_X;
    if (t->detail[0])
    {
        int ty = y + (h - font_h[F_LIST] - font_h[F_SUB] + 2) / 2;
        text(tx, ty, t->title, F_LIST, mix(under, C_TOAST_FG, vis));
        text(tx, ty + font_h[F_LIST] - 2, t->detail, F_SUB,
             mix(under, C_TOAST_DIM, vis));
    }
    else
        text(tx, y + (h - font_h[F_LIST]) / 2, t->title, F_LIST,
             mix(under, C_TOAST_FG, vis));
    if (t->bar != -1)
        w_bar(x, y + h - BAR_H, w, BAR_H, 0, t->bar, 256,
              mix(under, C_TOAST_TRACK, vis), mix(under, C_TOAST_DONE, vis));
    group_end();
}

struct envelope toast_env(int kind, unsigned long t0)
{
    return (struct envelope){ t0, T_TOAST_IN, toast_hold[kind], T_TOAST_OUT };
}

bool toast_at(const struct envelope *e, unsigned long now, int *dy, int *vis)
{
    int in;
    bool on = env_at(e, now, &in, vis);
    *dy = TOAST_RISE * (256 - in) / 256;
    return on;
}

void toast_text(struct toast *t, const char *s)
{
    char tmp[128], *d = tmp;
    if (*s == '\f')
        s++;
    for (; *s && d < tmp + sizeof(tmp) - 1; s++)
        *d++ = (*s == '\t' || *s == '\r' || *s == '\v' || *s == '\b' || *s == '\f')
               ? ' ' : *s;
    *d = '\0';
    char *nl = strchr(tmp, '\n');
    t->detail[0] = '\0';
    if (nl)
    {
        *nl = '\0';
        for (char *p = nl + 1; *p; p++)
            if (*p == '\n')
                *p = ' ';
        strlcpy(t->detail, fitted(nl + 1, fit_len(nl + 1, F_SUB, TOAST_TEXT_W)),
                    sizeof(t->detail));
    }
    else if (text_w(tmp, F_LIST) > TOAST_TEXT_W)
    {
        char l[2][64];
        int n;
        wrap2(tmp, F_LIST, TOAST_TEXT_W, l, &n, NULL);
        strlcpy(t->title, l[0], sizeof(t->title));
        strlcpy(t->detail, l[1], sizeof(t->detail));
        return;
    }
    strlcpy(t->title, fitted(tmp, fit_len(tmp, F_LIST, TOAST_TEXT_W)),
                sizeof(t->title));
}

/* ---------- the volume ring ---------- */
/* integer atan2: angle clockwise from 12 o'clock, 1024 per turn */
static const unsigned char atan_tab[65] = {
    0, 3, 5, 8, 10, 13, 15, 18, 20, 23, 25, 28, 30, 33, 35, 38, 40, 42, 45, 47,
    49, 52, 54, 56, 58, 61, 63, 65, 67, 69, 71, 74, 76, 78, 80, 82, 84, 85, 87,
    89, 91, 93, 95, 96, 98, 100, 102, 103, 105, 106, 108, 110, 111, 113, 114,
    116, 117, 119, 120, 121, 123, 124, 125, 127, 128,
};
int angle_cw(int dx, int dy)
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

/* antialiased ring pixels, computed once: offset, edge coverage and a tag
   (the angle for the gauge, the wave number for the speaker) */
#define RING_RO 44
#define RING_RI 36
struct ringpx { signed char x, y; unsigned char cov; short u; };
static struct ringpx ring[3000], waves[400];
static int nring, nwaves;

static int annulus(struct ringpx *t, int n, int max, int ro, int ri, int lo, int hi, int tag)
{
    for (int y = -ro - 1; y <= ro; y++)
        for (int x = -ro - 1; x <= ro; x++)
        {
            /* pixel centre at (x + .5, y + .5), in half pixels */
            int px = 2 * x + 1, py = 2 * y + 1;
            int d2 = px * px + py * py;                 /* 4 r^2 */
            int co = (4 * ro * ro - d2) * 64 / (4 * ro) + 128;  /* outer edge coverage */
            int ci = (d2 - 4 * ri * ri) * 64 / (4 * ri) + 128;  /* inner edge */
            int cov = clampi(MIN(co, ci), 0, 255);
            int a = angle_cw(px, py);
            if (!cov || a < lo || a > hi || n >= max)
                continue;
            t[n++] = (struct ringpx){ x, y, cov, tag < 0 ? a : tag };
        }
    return n;
}

void ring_init(void)
{
    nring = annulus(ring, 0, ARRAYLEN(ring), RING_RO, RING_RI, 0, 1023, -1);
    for (int i = 0; i < 3; i++)     /* the speaker's waves: 70 degree arcs */
        nwaves = annulus(waves, nwaves, ARRAYLEN(waves), 7 + 5 * i, 5 + 5 * i,
                         256 - 100, 256 + 100, i);
}

/* a full ring from 12 o'clock, filled clockwise up to pct; past cap, out of
   reach, the track fades; vis 0..256 */
static void draw_gauge(int cx, int cy, int pct, int cap, int vis)
{
    int lim = 1024 * pct / 100, top = 1024 * cap / 100;
    uint32_t on = spread(C_ACCENT), off = spread(C_TRACK);
    for (int i = 0; i < nring; i++)
    {
        const struct ringpx *r = &ring[i];
        int a = r->u >= top ? vis / 3 : vis;
        blend_at(cx + r->x, cy + r->y, r->u < lim ? on : off, (uint32_t)(r->cov * a) >> 11);
    }
}

/* a speaker, 28 px wide around cx: level 0 crossed out, else 1-3 waves lit */
static void draw_speaker(int cx, int cy, int level, unsigned bg, int vis)
{
    unsigned ink = mix(bg, C_FG, vis);
    int x = cx - 13;
    fill(x, cy - 4, 5, 9, ink);                 /* magnet */
    lcd_set_foreground(ink);
    for (int i = 0; i < 7; i++)                 /* cone */
        lcd_vline(x + 5 + i, cy - 4 - i, cy + 4 + i);
    int wx = x + 9;                             /* the waves' centre */
    if (level == 0)
    {
        for (int i = 0; i < 9; i++)
        {
            fill(wx + 6 + i, cy - 5 + i, 2, 2, ink);
            fill(wx + 6 + i, cy + 3 - i, 2, 2, ink);
        }
        return;
    }
    uint32_t c = spread(C_FG);
    for (int i = 0; i < nwaves; i++)
    {
        const struct ringpx *r = &waves[i];
        int k = r->u < level ? 256 : 56;        /* unlit waves stay faint */
        blend_at(wx + r->x, cy + r->y, c, (uint32_t)(r->cov * vis / 256 * k) >> 11);
    }
}

void w_volume(int cx, int cy, int pct, int cap, unsigned bg, int alpha)
{
    char buf[8];
    int va = group_begin(cy - RING_RO - 1, 2 * RING_RO + 2 + font_h[F_SUB], alpha);
    draw_gauge(cx, cy, pct, cap, va);
    draw_speaker(cx, cy, pct == 0 ? 0 : pct <= 33 ? 1 : pct <= 66 ? 2 : 3, bg, va);
    snprintf(buf, sizeof(buf), "%d%%", pct);
    text(cx - text_w(buf, F_SUB) / 2, cy + RING_RO + 1, buf, F_SUB, mix(bg, C_FG, va));
    group_end();
}

/* ---------- scrolling text ---------- */
#define SCR_FIRST_MS 1000       /* before the first pass */
#define SCR_PAUSE_MS 2500       /* between passes */
#define SCR_PX_S     30         /* speed, px a second */
#define SCR_GAP      40         /* px from the end to the start coming round */
#define SCR_FADE     10         /* px */
#define SCR_MAX_H    32
static struct scroller {
    uintptr_t key;              /* what it shows: a new one waits again */
    unsigned long t0;           /* us, its pause's start */
    unsigned frame;             /* the frame it was last in */
    int x, y, w, h;             /* on the screen */
    int f, tw, off;
    unsigned fg;
    char s[128];
    fb_data bg[LCD_WIDTH * SCR_MAX_H];
} scr[SCR_N];
static unsigned scr_frame;      /* frames drawn */

/* a pass, ms */
static unsigned long scr_pass_ms(const struct scroller *s)
{
    return (unsigned long)(s->tw + SCR_GAP) * 1000 / SCR_PX_S;
}

/* ms into the current pass and its pause, -1 in the first pause */
static long scr_t(const struct scroller *s, unsigned long now)
{
    unsigned long e = (now - s->t0) / 1000;
    if (e < SCR_FIRST_MS)
        return -1;
    return (long)((e - SCR_FIRST_MS) % (scr_pass_ms(s) + SCR_PAUSE_MS));
}

static int scr_off(const struct scroller *s, unsigned long now)
{
    long t = scr_t(s, now);
    return t < 0 || (unsigned long)t >= scr_pass_ms(s) ? 0 : (int)(t * SCR_PX_S / 1000);
}

bool scr_text(int i, uintptr_t key, int x, int y, int w, const char *str, int f,
              unsigned fg)
{
    struct scroller *s = &scr[i];
    x += clip_x;
    y += clip_y;
    int h = font_h[f];
    if (h > SCR_MAX_H || w <= 2 * SCR_FADE || x < bl_x0 || y < bl_y0 || x + w > bl_x1
        || y + h > bl_y1)
        return false;
    if (s->key != key || s->frame + 1 != scr_frame)
    {
        s->key = key;
        s->t0 = now_us;
    }
    s->frame = scr_frame;
    s->x = x; s->y = y; s->w = w; s->h = h;
    s->f = f;
    s->fg = fg;
    strlcpy(s->s, str, sizeof(s->s));
    s->tw = text_w(s->s, f);
    return true;
}

/* its background as kept, the text over it at its offset, faded at the
   edges: on the left as it leaves, on the right where it is cut */
static void scr_paint(const struct scroller *s)
{
    for (int r = 0; r < s->h; r++)
        memcpy(fb + (s->y + r) * fb_stride + s->x, s->bg + r * s->w,
                   s->w * sizeof(fb_data));
    use_clip(s->x, s->y, s->w, s->h);
    text(-s->off, 0, s->s, s->f, s->fg);
    if (s->tw + SCR_GAP - s->off < s->w)
        text(s->tw + SCR_GAP - s->off, 0, s->s, s->f, s->fg);
    use_full();
    int left = MIN(s->off, SCR_FADE);
    for (int d = 0; d < SCR_FADE; d++)
    {
        uint32_t a = 32 - 32 * (d + 1) / (SCR_FADE + 1);    /* of the background */
        for (int r = 0; r < s->h; r++)
        {
            const fb_data *b = s->bg + r * s->w;
            blend_at(s->x + s->w - 1 - d, s->y + r, spread(b[s->w - 1 - d]), a);
            if (left)
                blend_at(s->x + d, s->y + r, spread(b[d]), a * left / SCR_FADE);
        }
    }
}

void scr_frame_begin(void)
{
    scr_frame++;
}

void scr_frame_end(void)
{
    use_full();
    for (int i = 0; i < SCR_N; i++)
    {
        struct scroller *s = &scr[i];
        if (s->frame != scr_frame)
            continue;
        for (int r = 0; r < s->h; r++)
            memcpy(s->bg + r * s->w, fb + (s->y + r) * fb_stride + s->x,
                       s->w * sizeof(fb_data));
        s->off = scr_off(s, now_us);
        scr_paint(s);
    }
}

long scr_next(unsigned long now)
{
    long due = -1;
    for (int i = 0; i < SCR_N; i++)
    {
        const struct scroller *s = &scr[i];
        if (s->frame != scr_frame)
            continue;
        long t = scr_t(s, now), pass = (long)scr_pass_ms(s);
        long ms = scr_off(s, now) != s->off ? 0
                : t < 0 ? (long)(SCR_FIRST_MS - (now - s->t0) / 1000)
                : t >= pass ? pass + SCR_PAUSE_MS - t
                : ((s->off + 1) * 1000 + SCR_PX_S - 1) / SCR_PX_S - t;
        if (due < 0 || ms < due)
            due = ms;
    }
    return due;
}

void scr_step(unsigned long now)
{
    for (int i = 0; i < SCR_N; i++)
    {
        struct scroller *s = &scr[i];
        int off = scr_off(s, now);
        if (s->frame != scr_frame || off == s->off)
            continue;
        s->off = off;
        scr_paint(s);
        lcd_update_rect(s->x, s->y, s->w, s->h);
    }
}

/* group opacity: rows y..y+h of the full width are kept before a part is
   drawn opaque, then given back at 256 - alpha, so the part shows at
   alpha over whatever was under it, a cover as well as the background */
#define GROUP_ROWS 128
static fb_data group_under[GROUP_ROWS * LCD_WIDTH];
static int group_y, group_h, group_a = 256;

int group_begin(int y, int h, int alpha)
{
    group_a = 256;
    if (alpha <= 0 || alpha >= 256)
        return alpha;
    int y1 = MIN(y + h, LCD_HEIGHT);
    y = MAX(y, 0);
    if (y1 <= y || y1 - y > GROUP_ROWS)
        return alpha;
    group_y = y;
    group_h = y1 - y;
    group_a = alpha;
    for (int j = 0; j < group_h; j++)
        memcpy(&group_under[j * LCD_WIDTH], fb + (y + j) * fb_stride,
                   LCD_WIDTH * sizeof(fb_data));
    return 256;
}

void group_end(void)
{
    if (group_a >= 256)
        return;
    uint32_t a = (uint32_t)group_a >> 3;
    for (int j = 0; j < group_h; j++)
    {
        const fb_data *u = &group_under[j * LCD_WIDTH];
        fb_data *d = fb + (group_y + j) * fb_stride;
        for (int i = 0; i < LCD_WIDTH; i++)
        {
            if (d[i] == u[i])
                continue;
            uint32_t o = spread(u[i]);
            uint32_t n = ((((spread(d[i]) - o) * a) >> 5) + o) & M_GRB;
            d[i] = (fb_data)(n | (n >> 16));
        }
    }
    group_a = 256;
}

/* ---------- strokes ---------- */
int isqrt(unsigned v)
{
    unsigned r = 0, b = 1u << 30;
    while (b > v)
        b >>= 2;
    while (b)
    {
        if (v >= r + b)
        {
            v -= r + b;
            r = (r >> 1) + b;
        }
        else
            r >>= 1;
        b >>= 2;
    }
    return r;
}

/* the clip's origin added: capsule() draws in screen pixels */
void w_check(int x, int cy, unsigned c, int alpha)
{
    x += clip_x;
    cy += clip_y;
    capsule(x * 64, cy * 64, (x + 4) * 64, (cy + 4) * 64, 77, c, alpha);
    capsule((x + 4) * 64, (cy + 4) * 64, (x + 11) * 64, (cy - 5) * 64, 77, c, alpha);
}

/* a filled disc of radius r (1/64 px), centred in the viewport */
void w_dot(int cx, int cy, int r, unsigned c, int alpha)
{
    int x = (cx + clip_x) * 64 + 32, y = (cy + clip_y) * 64 + 32;
    capsule(x, y, x, y, r, c, alpha);
}

/* done of all as an arc clockwise from 12 o'clock, the rest of the ring
   in the same colour at track_a (0..256), so it reads on a selected row
   as on a plain one. Centre in the viewport, centre radius r and half
   stroke hw in 1/64 px. A share that has begun always shows an arc, and
   only a whole one closes the ring */
void w_ring(int cx, int cy, int r, int hw, long done, long all,
            unsigned c, int track_a, int alpha)
{
    int ang = all > 0 ? (int)((int64_t)1024 * done / all) : 0;
    if (done > 0 && done < all)
        ang = clampi(ang, 128, 960);
    uint32_t cs = spread(c);
    int x64 = (cx + clip_x) * 64 + 32, y64 = (cy + clip_y) * 64 + 32, ro = r + hw;
    int x0 = MAX((x64 - ro) >> 6, bl_x0), x1 = MIN((x64 + ro) >> 6, bl_x1 - 1);
    int y0 = MAX((y64 - ro) >> 6, bl_y0), y1 = MIN((y64 + ro) >> 6, bl_y1 - 1);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
        {
            int dx = (x << 6) + 32 - x64, dy = (y << 6) + 32 - y64;
            int d = isqrt(dx * dx + dy * dy);
            int cv = cov64(hw - (d > r ? d - r : r - d));
            if (!cv)
                continue;
            /* the arc's two edges are sampled four times a pixel: a ring
               this small shows their steps otherwise */
            int lit = 0;
            for (int s = 0; s < 4; s++)
                lit += angle_cw(dx + (s & 1 ? 16 : -16), dy + (s & 2 ? 16 : -16)) < ang;
            int pa = track_a + (256 - track_a) * lit / 4;
            blend_at(x, y, cs, (uint32_t)(((cv * alpha) >> 4) * pa) >> 13);
        }
}

/* a segment with round ends, anti-aliased, kept inside the clip; ends and
   half width in 1/64 px */
void capsule(int ax, int ay, int bx, int by, int hw, unsigned c, int alpha)
{
    int dx = bx - ax, dy = by - ay;
    int len = MAX(isqrt(dx * dx + dy * dy), 1);
    uint32_t cs = spread(c);
    int x0 = MAX((MIN(ax, bx) - hw) >> 6, bl_x0), x1 = MIN((MAX(ax, bx) + hw) >> 6, bl_x1 - 1);
    int y0 = MAX((MIN(ay, by) - hw) >> 6, bl_y0), y1 = MIN((MAX(ay, by) + hw) >> 6, bl_y1 - 1);
    for (int y = y0; y <= y1; y++)
        for (int x = x0; x <= x1; x++)
        {
            int px = (x << 6) + 32 - ax, py = (y << 6) + 32 - ay;
            int t = (px * dx + py * dy) / len, d;
            if (t <= 0)
                d = isqrt(px * px + py * py);
            else if (t >= len)
                d = isqrt((px - dx) * (px - dx) + (py - dy) * (py - dy));
            else
            {
                d = (px * dy - py * dx) / len;
                d = d < 0 ? -d : d;
            }
            int cv = cov64(hw - d);
            if (cv)
                blend_at(x, y, cs, (uint32_t)(cv * alpha) >> 9);
        }
}
