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

/* The interface: home, the library, Now Playing and Settings, on a scene
   of sliding columns. The root menu loop hands it the screen
   (shell_screen); it hands it back for the core's own screens (the
   settings it does not draw) and comes back where it was. No file or
   plugin browser: the files are the computer's business.

   - Music columns from the real database: Artist / Album / Genre, then
     albums, then tracks (a genre goes straight to its tracks). Columns slide
     between fixed slots, the title slides at its own pace, the active
     column's selection sits on a fixed focus line and opens its row's
     margins; the passive column sits under a header block, on the active
     column's row grid, its labels flushed right and muted. Deeper levels
     drop the title: the artist / album name heads the screen, and an
     album's tracks run full width under its cover.
   - Settings: the System panel's settings, inline (switch, slider that
     captures the wheel, choice row, headers); its other rows open the
     core's screens.
   - Now Playing, opened by a long press on PLAY, staggered in. The wheel
     sets the volume (a ring over the cover), SELECT starts a lookup in the
     track (wheel, SELECT to jump, MENU to cancel), a held PREV / NEXT
     winds, a long SELECT brings the chips (shuffle, repeat and, for a
     podcast or an audiobook, the speed), a long PLAY the queue.
   - Podcasts: shows, then episodes; a long SELECT marks one played or
     unplayed again.
   - Album covers: a thumbnail on every album row, the cover over an
     album's tracks and in Now Playing. A background thread decodes each
     cover once into ROCKBOX_DIR/covers, then only reads it back.

   Every frame is drawn in full straight into the framebuffer: lcd_update()
   copies it out to the DMA buffer, so the next frame can be drawn while the
   LCD is still being fed. Frame times are logged per animation to
   ROCKBOX_DIR/frames.txt each time the interface hands the screen over,
   with a breakdown of every frame that came late.

   Colours, sizes and positions are the "Plat" theme of the Penpot mock-ups;
   the fonts are Red Hat Display converted with tools/convttf.

   It still calls the core through the plugin API's table (rb), as it did
   as a plugin. */

#include "plugin.h"
#include "cuesheet.h"
#include "root_menu.h"
#include "menus/exported_menus.h"
#include "shell/shell.h"
#include "powermgmt.h"
#include "mv.h"
#include "timefuncs.h"
#include "fixedpoint.h"
#include "bitmaps/usb_dock.h"
#include "boot_art.h"
#include "button.h"
#include "rolo.h"

const struct plugin_api *rb;    /* plugin.h's, for the core here */

/* ---------- timer ---------- */
#if CONFIG_CPU == S5L8702 || CONFIG_CPU == S5L8720
#define NOW_US()    (*(volatile unsigned long *)0x3C7000B4)   /* TECNT, 1 us */
#else
#define NOW_US()    ((unsigned long)*rb->current_tick * (1000000ul / HZ))
#endif

/* the CPU idles at a quarter of its speed: a button keeps it up for a
   second, nothing more, so a cover fading in later was drawn at 54 MHz.
   Each thread holds its own boost: *up is its state. */
static void boost(bool *up, bool on)
{
#if defined(HAVE_ADJUSTABLE_CPU_FREQ) && !defined(SIMULATOR) && !defined(CPU_BOOST_LOGGING)
    if (*up != on)
    {
        *up = on;
        rb->cpu_boost(on);
    }
#else
    (void)up;
    (void)on;
#endif
}

/* ---------- themes: Plat in an accent, Affiche and Ludique in a
   colorway; each light or dark ---------- */
enum { TH_PLAT, TH_AFFICHE, TH_LUDIQUE };
/* the colours by role, set by pal_apply from the settings */
static struct pal {
    bool dark;
    unsigned bg, fg, muted, surface, accent, onsel, sep, passive, track;
    unsigned line;          /* the full screens' drawings: the accent where it reads */
    /* toasts: the other way round from the screen, their icons in the
       kinds' colours; done is the accent as the other variant has it */
    unsigned toast, toast_fg, toast_dim, toast_track;
    unsigned toast_done, toast_tick, toast_info, toast_warn, toast_error;
} pal;
#define C_BG        (pal.bg)
#define C_FG        (pal.fg)
#define C_MUTED     (pal.muted)
#define C_SURFACE   (pal.surface)
#define C_ACCENT    (pal.accent)
#define C_ONSEL     (pal.onsel)
#define C_LINE      (pal.line)
#define C_SEP       (pal.sep)
#define C_SEL       (pal.accent)
#define C_PASSIVE   (pal.passive)
#define C_TRACK     (pal.track)
#define C_TOAST     (pal.toast)
#define C_TOAST_FG  (pal.toast_fg)
#define C_TOAST_DIM (pal.toast_dim)
#define C_TOAST_TRACK (pal.toast_track)
#define C_TOAST_DONE  (pal.toast_done)
#define C_TOAST_TICK  (pal.toast_tick)
#define C_TOAST_INFO  (pal.toast_info)
#define C_TOAST_WARN  (pal.toast_warn)
#define C_TOAST_ERROR (pal.toast_error)
#define C_EMPTY     LCD_RGBPACK(0xe5, 0x48, 0x4d)    /* the battery's last sliver */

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
/* home's labels sit in by their distance from the selection (a bell);
   off: one left edge, the text style alone marks the selection */
#define HOME_BELL   false
/* Now Playing's cover on home: true fills the panel's height and runs
   past its sides, cut at the panel's left edge; false sits it inside */
#define HOME_ART_FILL true

/* what a theme sets besides its colours and fonts */
struct metrics {
    short row_h, row_sel_h;     /* size.list.row, row-selected */
    short row2_h, row2_sel_h;   /* two-line rows: label + muted detail */
    short lead_cut;             /* lines of a block sit tighter than the
                                   fonts' height: their line gap's share */
    short hdr_y;                /* context line, under the title */
    bool caps;                  /* captions in capitals */
    short radius;               /* the selection's, the toast's, the cover's */
    short prog_h;               /* Now Playing's progress bar */
};
static const struct metrics theme_metrics[3] = {
    { 26, 32, 40, 46, 4, 56, false, 0, 4 },     /* Plat */
    { 26, 34, 40, 48, 0, 60, true, 0, 6 },      /* Affiche */
    { 28, 36, 42, 50, 1, 54, false, 14, 8 },    /* Ludique */
};
static const struct metrics *met = &theme_metrics[0];
#define ROW_H       (met->row_h)
#define ROW_SEL_H   (met->row_sel_h)
#define ROW2_H      (met->row2_h)
#define ROW2_SEL_H  (met->row2_sel_h)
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
#define TITLE_Y     20
#define TITLE_STEP  48      /* layout.title.step */
#define HDR_Y       (met->hdr_y)
#define HDR_Y2      24      /* deeper levels: no title, the name heads the block */
#define HDR_BAR_W   56      /* a wait's bar, after its name in the header */
#define LEAD_CUT    (met->lead_cut)
#define ART2_X      184     /* layout.art.l2.x */
#define ART2_Y      (-40)   /* layout.art.l2.y */
#define ART2_H      140
#define WIDE_FOCUS  168     /* levels 2+: one list under the header and cover */
#define SB_H        16      /* statusbar.height */
#define FADE_H      24      /* bg -> transparent band where lists get cut */

#define T_LEVEL     260     /* ms, enter / leave a level */
#define T_NP_OPEN   300
#define T_NP_CLOSE  230
#define T_NP_STAGE  200     /* each staggered part of Now Playing */
#define T_QUEUE     260
#define T_EDIT      150
#define T_MORPH     320     /* home: an entry's label into its section's title */
#define HOME_STAGGER 22     /* ms between two rows leaving or entering home */
#define T_OPEN      170     /* selected row opening its margins */
#define T_VOL_SHOW  1200    /* volume gauge stays up after the last change */
#define T_VOL_FADE  300
#define T_SEEK_IDLE 3000    /* a lookup left alone jumps there */
#define SCROLL_TAU  75      /* ms, time constant of the list chasing its target */
#define HITCH_US    60000   /* a frame later than this gets its breakdown logged */

/* ---------- fonts ---------- */
enum { F_TITLE, F_HEAD, F_LIST, F_LISTB, F_SUB, F_CAP, F_HOME, F_ROW2, F_COUNT };
/* each theme's, by role; Affiche's and Ludique's as their Penpot boards */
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
static const char *const big_font_files[3] = {
    FONT_DIR "/28-RedHatDisplay-Black.fnt",
    FONT_DIR "/28-Archivo-Black.fnt",
    FONT_DIR "/28-Fredoka-SemiBold.fnt",
};
static int fonts[F_COUNT];
static int font_h[F_COUNT];
static int font_theme = -1;     /* whose fonts are loaded */
static int font_gen;            /* rows' measures are of this load's */
static bool fonts_missing;
static void load_fonts(void);

/* ---------- screen ---------- */
static struct viewport vp_full, vp_clip;
static fb_data *fb;
static int fb_stride;
static unsigned long now_us;
/* text drawn in the current frame: the longest single call, and all of it */
static unsigned long text_max_us, text_sum_us;
/* what home reads at start: library counts, podcasts, the resume track */
static unsigned long home_us[3];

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

/* the variant the settings ask for, auto's by the clock: true when the
   colours changed */
static bool pal_apply(void)
{
    const struct user_settings *gs = rb->global_settings;
    bool dark = gs->shell_appearance == 1;
    if (gs->shell_appearance == 2)
    {
        struct tm *tm = rb->get_time();
        int now = tm ? tm->tm_hour * 60 + tm->tm_min : 12 * 60;
        int d = gs->shell_dark_from, l = gs->shell_light_from;
        dark = d < l ? now >= d && now < l : d > l && (now >= d || now < l);
    }
    int a = clampi(gs->shell_accent, 0, (int)ARRAYLEN(accents) - 1);
    struct pal p;
    rb->memset(&p, 0, sizeof(p));    /* the padding too: memcmp below */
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
    if (!rb->memcmp(&p, &pal, sizeof(p)))
        return false;
    pal = p;
    return true;
}

static void fill(int x, int y, int w, int h, unsigned c)
{
    if (w <= 0 || h <= 0)
        return;
    rb->lcd_set_foreground(c);
    rb->lcd_fillrect(x, y, w, h);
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

static int text_w(const char *s, int f)
{
    char buf[128];
    int w, h;
    s = capped(s, f, buf, sizeof(buf));
    rb->font_getstringsize((const unsigned char *)s, &w, &h, fonts[f]);
    return w;
}

static void text(int x, int y, const char *s, int f, unsigned c)
{
    char buf[128];
    unsigned long t0 = NOW_US();
    s = capped(s, f, buf, sizeof(buf));
    rb->lcd_setfont(fonts[f]);
    rb->lcd_set_foreground(c);
    rb->lcd_putsxy(x, y, (const unsigned char *)s);
    unsigned long dt = NOW_US() - t0;
    text_sum_us += dt;
    if (dt > text_max_us)
        text_max_us = dt;
}

static void text_right(int xr, int y, const char *s, int f, unsigned c)
{
    text(xr - text_w(s, f), y, s, f, c);
}

/* a row's cached measure, of the fonts loaded now */
#define FIT_KEY(k) ((k) + (font_gen & 31) * 1024)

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

/* the clip in screen coordinates, for what is drawn straight into the
   framebuffer */
static int bl_x0, bl_y0, bl_x1 = LCD_WIDTH, bl_y1 = LCD_HEIGHT;
static int clip_x, clip_y;      /* the viewport's origin on the screen */

static void use_full(void)
{
    rb->lcd_set_viewport(&vp_full);
    rb->lcd_set_drawmode(DRMODE_FG);
    clip_x = clip_y = 0;
    bl_x0 = bl_y0 = 0;
    bl_x1 = LCD_WIDTH;
    bl_y1 = LCD_HEIGHT;
}

/* clip to a rectangle: drawing coordinates become relative to it */
static void use_clip(int x, int y, int w, int h)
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
    unsigned long span_us, max_gap_us, draw_us, max_draw_us, art_max;
    int dec_frames;         /* frames drawn while a cover was being decoded */
    unsigned long node_max; /* the slowest node drawn, and its kind */
    int node_kind;
    unsigned long text_max, text_sum;   /* one text call, all of a frame's */
};
/* where the time went between two frames: the previous frame's draw and
   lcd_update, then outside our code, input, per-frame update, get_time */
struct seg { unsigned long draw, lcd, outside, input, update, clock; };
struct hitch {
    int session, frame;
    unsigned long gap;
    struct seg s;
    unsigned long art;      /* covers drawn in the frame whose draw is reported */
    bool dec;               /* a cover was being decoded */
    int audio, pl_index;
    unsigned long elapsed;
};
static struct session sessions[MAX_SESSIONS];
static struct hitch hitches[MAX_HITCHES];
static int nsessions, nhitches;
static struct session *cur_sess;
static unsigned long last_frame_us;
static bool art_decoding, dec_prev;     /* the loader is in a decode */
/* time spent drawing covers in the last two frames */
static unsigned long us_art, art_prev;
/* the slowest scene node of the frame being drawn */
static unsigned long node_worst_us;
static int node_worst_kind;
static const char *kind_name(int k);
static const char *pending_what = "idle";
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
            h->art = art_prev;
            h->dec = dec_prev;
            struct mp3entry *id3 = (h->audio & AUDIO_STATUS_PLAY) ? rb->audio_current_track() : NULL;
            h->elapsed = id3 ? id3->elapsed : 0;
        }
    }
    cur_sess->frames++;
    cur_sess->draw_us += draw_us;
    if (draw_us > cur_sess->max_draw_us)
        cur_sess->max_draw_us = draw_us;
    if (us_art > cur_sess->art_max)
        cur_sess->art_max = us_art;
    cur_sess->dec_frames += art_decoding;
    if (node_worst_us > cur_sess->node_max)
    {
        cur_sess->node_max = node_worst_us;
        cur_sess->node_kind = node_worst_kind;
    }
    cur_sess->text_max = MAX(cur_sess->text_max, text_max_us);
    cur_sess->text_sum = MAX(cur_sess->text_sum, text_sum_us);
    last_frame_us = start_us;
}

static void session_end(void)
{
    if (!cur_sess)
        return;
    if (cur_sess->frames < 2)
    {
        nsessions--;        /* a single redraw is not an animation */
        while (nhitches > 0 && hitches[nhitches - 1].session >= nsessions)
            nhitches--;
    }
    cur_sess = NULL;
    pending_what = "idle";  /* its label is spent */
}

#define MS(us) (us) / 1000, (us) / 100 % 10
static void art_log(int fd);
static void write_log(void)
{
    int fd = rb->open(ROCKBOX_DIR "/frames.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    rb->fdprintf(fd, "frame log (%s)\n", fonts_missing ?
                 "FONTS MISSING, UI font used" : "Red Hat Display");
    rb->fdprintf(fd, "#  what           frames  span_ms  fps   max_gap_ms  draw_avg_ms  draw_max_ms  art_max_ms  decoding  slowest_node  text: one_call frame\n");
    for (int i = 0; i < nsessions; i++)
    {
        struct session *s = &sessions[i];
        int gaps = s->frames - 1;
        unsigned long fps10 = s->span_us ? (unsigned long)(10000000ull * gaps / s->span_us) : 0;
        unsigned long avg = s->draw_us / s->frames;
        rb->fdprintf(fd, "%-2d %-14s %6d %8lu %3lu.%lu %8lu.%lu %9lu.%lu %10lu.%lu %8lu.%lu %9d  %s %lu.%lu  %lu.%lu %lu.%lu\n",
                     i, s->what, s->frames, s->span_us / 1000, fps10 / 10, fps10 % 10,
                     MS(s->max_gap_us), MS(avg), MS(s->max_draw_us), MS(s->art_max),
                     s->dec_frames, kind_name(s->node_kind), MS(s->node_max),
                     MS(s->text_max), MS(s->text_sum));
    }
    rb->fdprintf(fd, "\nlate frames (gap > %d ms), ms: gap = draw + lcd_update + outside + input + update + get_time\n",
                 HITCH_US / 1000);
    for (int i = 0; i < nhitches; i++)
    {
        struct hitch *h = &hitches[i];
        rb->fdprintf(fd, "#%d frame %d: %lu.%lu = %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu"
                         "  audio %x, track %d at %lu.%lus, covers %lu.%lu%s\n",
                     h->session, h->frame, MS(h->gap), MS(h->s.draw), MS(h->s.lcd),
                     MS(h->s.outside), MS(h->s.input), MS(h->s.update), MS(h->s.clock),
                     h->audio, h->pl_index, h->elapsed / 1000, h->elapsed / 100 % 10,
                     MS(h->art), h->dec ? ", decoding" : "");
    }
    if (!nhitches)
        rb->fdprintf(fd, "none\n");
    art_log(fd);
    rb->fdprintf(fd, "home: library counts %lu.%lu ms, podcasts %lu.%lu ms, resume %lu.%lu ms\n",
                 MS(home_us[0]), MS(home_us[1]), MS(home_us[2]));
    rb->close(fd);
}

/* ---------- data ---------- */
enum colkind { K_ROOT, K_ARTISTS, K_ALBUMS, K_GENRES, K_TRACKS, K_PANEL, K_QUEUE,
               K_HOME, K_SOON, K_SETS, K_SHOWS, K_EPISODES, K_PLAYLISTS, K_PLTRACKS,
               K_BOOKS, K_CHAPTERS, K_MENU };

struct item {
    const char *name;
    const char *sub;        /* second, muted line: artist, album */
    const char *file;       /* tracks */
    int32_t seek;           /* tag file position, for filters */
    int sort;
    uint32_t key;           /* albums, shows: their cover */
    union {
        /* episodes, chapters: length and resume position; books: time
           left and length; ms */
        struct { int32_t len, at; };
        /* playlists: the second track, whose cover is under the first's */
        struct { const char *file2; uint32_t key2; };
    };
    int32_t idx;            /* episodes: their database entry; chapters:
                               when heard last, INT32_MIN never */
    short fit_w, fit_len;   /* cached ellipsis for the last width and weight,
                               and fonts (FIT_KEY) */
    short sfit_w, sfit_len; /* the same for the second line */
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
    bool two;               /* rows carry a second line */
    int filt_tag[2];
    int32_t filt_seek[2];
    int nfilt;
    uint32_t show;          /* episodes: their show's key, 0: those under way;
                               chapters: their book's */
    const char *title, *author;     /* chapters: their book's */
    struct arena *ar;
    struct pstate *ps;      /* a settings panel's rows */
    bool pick;              /* playlists: Add to Playlist's, to choose one */
};

/* header block: a name (2 lines max), a detail line and a count */
struct header {
    int font;
    char ctx[2][64];
    int lines;
    char sub[64];
    char count[48];
    bool busy;              /* the count names a work under way: */
    int wait;               /* its bar, db_progress()'s */
};

/* four of lists, and a context menu one deeper than the last */
#define MAX_LEVELS 5
static struct column cols[MAX_LEVELS];
static struct arena arenas[MAX_LEVELS];
static struct header hdrs[MAX_LEVELS];
static int depth;           /* current level */
static bool cols_busy;      /* a column is being loaded: no art prefetch */
static bool np_open;        /* Now Playing, target state */

static struct item root_items[] = {
    { .name = "Artist" }, { .name = "Album" }, { .name = "Genre" },
};
static const char *const root_ctx[] = { "by artist", "by album", "by genre" };

/* ---------- context menus ---------- */
/* A long SELECT on a list's row opens its menu as one level more: the
   list goes passive on the left, the menu is the active column, its row
   on the focus line; MENU closes it. Up next has the same over Now
   Playing. A row's action is its item's sort. */
enum { MA_SEP, MA_NEXT, MA_QUEUE, MA_INFO, MA_PLAYED, MA_CHAPTERS, MA_FINISHED,
       MA_REMOVE, MA_MOVE, MA_RESHUFFLE, MA_PAUSE, MA_RATING, MA_ADDPL, MA_RENAME,
       MA_PLMOVE, MA_DELETE, MA_CANCEL, MA_DELETE_OK, MA_SAVEPL, MA_PLREMOVE,
       MA_PLREMOVE_OK };
#define MENU_MAX    8
#define MENU_SEP_H  9
static struct item menu_items[MENU_MAX];    /* the browser's menu */
static struct item qm_items[MENU_MAX];      /* Up next's */
static struct column qmcol;
static bool qm_open;        /* Up next's menu, target state */
static int qm_p;            /* 0..256, how far it is open, linear */
static int qm_from;
static unsigned long qm_t0;
static int qm_k;            /* the Up next row it is for */
static bool q_moving;       /* a row lifted, the wheel moves it */
static int q_move_from;
static bool pl_moving;      /* the same for a playlist, or a playlist's track */
static int pl_move_from;
static bool rate_edit;      /* the wheel sets the playing track's rating */
static int rate_v;          /* 0..10, half stars */

/* ---------- home ---------- */
enum { H_NP, H_MUSIC, H_PODCASTS, H_BOOKS, H_PLAYLISTS, H_SETTINGS, H_COUNT };
static const char *const home_names[H_COUNT] = {
    "Now Playing", "Music", "Podcasts", "Audiobooks", "Playlists", "Settings",
};
static struct column hcol;              /* the home menu */
static struct item home_items[H_COUNT];
static int home_ent[H_COUNT];           /* row -> entry: Now Playing drops out
                                           when nothing plays nor can resume */
static bool home_on;                    /* home is the screen, target state */
static int section = H_MUSIC;           /* what the browser shows */
static bool resume_ok, resume_pending;
static char resume_path[MAX_PATH];
static uint32_t resume_key, resume_show;
static struct mp3entry resume_id3;     /* its tags, valid with resume_ok */
static int lib_albums, lib_artists, lib_tracks, n_playlists;
static struct {
    bool any, in_prog;
    char show[52], ep[64], path[MAX_PATH];
    uint32_t key;
    int left_min, unread;
} pod;
static void pod_scan(void);
/* the book heard last, for home's panel; left_other: what is left of its
   files but the one playing, which counts down live */
static struct {
    bool heard;
    int count;
    char title[52], author[52], path[MAX_PATH];
    uint32_t key;
    long left_other, left_file;
} bk;
static void book_scan(void);
static char pod_art_path[MAX_PATH];     /* an episode of the show listed */
static const char *soon_ctx, *soon_count;   /* what an empty page says */

/* settings: the core's categories, each a panel of rows bound to the
   core's own settings, which apply and save at once; links open screens
   only the core has */
enum pkind { P_HEADER, P_SETTING, P_LINK, P_INFO, P_PANEL };
/* what an info row reads, in its off */
enum { INFO_VERSION, INFO_STORAGE, INFO_BATTERY };
/* steps: a value SELECT steps through, though the core's setting is one
   that would slide */
struct prow { enum pkind kind; int lang; const char *text; size_t off; bool steps; };
#define PR_HEAD(l)      { P_HEADER, (l), NULL, 0, false }
#define PR_SET(l, f)    { P_SETTING, (l), NULL, offsetof(struct user_settings, f), false }
#define PR_LINK(l)      { P_LINK, (l), NULL, 0, false }
#define PR_INFO(t, id)  { P_INFO, -1, (t), (id), false }
static const struct prow sound_rows[] = {
    PR_LINK(LANG_EQUALIZER),
    { P_PANEL, -1, "Audio Effects", 0, false },
    /* ReplayGain in one switch: replaygain_type's row */
    { P_SETTING, -1, "Sound Check", offsetof(struct user_settings, replaygain_settings.type), false },
    PR_HEAD(LANG_HEADPHONES),
    PR_SET(LANG_HEADPHONE_PLUG_RESUME, unplug_resume),
    PR_SET(LANG_VOLUME_LIMIT, volume_limit),
};
/* Sound's Audio Effects, a panel of its own; Volume Leveling is the
   compressor's settings at once, under its threshold's offset */
static const struct prow fx_rows[] = {
    { P_SETTING, -1, "Stereo Width", offsetof(struct user_settings, stereo_width), false },
    { P_SETTING, -1, "Surround", offsetof(struct user_settings, surround_enabled), false },
    { P_SETTING, -1, "Bass Depth", offsetof(struct user_settings, pbe), true },
    { P_SETTING, -1, "Ear Fatigue Reduction", offsetof(struct user_settings, afr_enabled), false },
    { P_SETTING, -1, "Volume Leveling",
      offsetof(struct user_settings, compressor_settings.threshold), true },
};
static const struct prow display_rows[] = {
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    PR_SET(LANG_BRIGHTNESS, brightness),
#endif
    PR_SET(LANG_BACKLIGHT, backlight_timeout),
    { P_SETTING, -1, "Scrolling Text", offsetof(struct user_settings, shell_scroll), false },
    PR_HEAD(LANG_SHELL_THEME),
    PR_SET(LANG_SHELL_STYLE, shell_theme),
    PR_SET(LANG_ACCENT_COLOUR, shell_accent),   /* the theme's own only */
    PR_SET(LANG_COLORWAY, shell_affiche_cw),
    PR_SET(LANG_COLORWAY, shell_ludique_cw),
    PR_SET(LANG_APPEARANCE, shell_appearance),
    PR_SET(LANG_DARK_FROM, shell_dark_from),    /* auto's only */
    PR_SET(LANG_LIGHT_FROM, shell_light_from),
};
static const struct prow general_rows[] = {
    PR_SET(LANG_POWEROFF_IDLE, poweroff),
#if BATTERY_CAPACITY_INC > 0
    /* a battery swapped for a bigger one: its level and time left need it */
    PR_SET(LANG_BATTERY_CAPACITY, battery_capacity),
#endif
#ifdef HAVE_HARDWARE_CLICK
    { P_SETTING, LANG_KEYCLICK_HARDWARE, "Wheel Clicks",
      offsetof(struct user_settings, keyclick_hardware), false },
#endif
    PR_LINK(LANG_TIME_MENU),
    PR_LINK(LANG_LANGUAGE),
    { P_HEADER, -1, "Music", 0, false },
    PR_SET(LANG_TAGCACHE_AUTOUPDATE, tagcache_autoupdate),
    PR_HEAD(LANG_ABOUT),
    PR_INFO("Version", INFO_VERSION),
    PR_INFO("Storage", INFO_STORAGE),
    PR_INFO("Battery", INFO_BATTERY),
    PR_LINK(LANG_LEGAL_NOTICES),
};
/* the core's System screen, in its order: no rows, a core screen */
static const struct { int lang; const struct prow *rows; int n; } pcats[] = {
    { LANG_SOUND,       sound_rows,   ARRAYLEN(sound_rows) },
    { LANG_DISPLAY,     display_rows, ARRAYLEN(display_rows) },
    { LANG_GENERAL,     general_rows, ARRAYLEN(general_rows) },
    { LANG_ADVANCED,    NULL, 0 },
};
#define NPCATS ((int)ARRAYLEN(pcats))
#define PROWS_MAX 12
static struct item pcat_items[NPCATS];
/* a panel's rows, those shown, and their settings; a category's panel
   and Audio Effects, over it, each have theirs */
struct pstate {
    const struct prow *src;
    int nsrc;
    struct prow rows[PROWS_MAX];
    const struct settings_list *set[PROWS_MAX];
    struct item items[PROWS_MAX];
};
static struct pstate pst[2];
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

/* a genre's tracks: by artist and album, then in album order */
static int cmp_genre_track(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    int r = rb->strcasecmp(x->sub ? x->sub : "", y->sub ? y->sub : "");
    return r ? r : cmp_track(a, b);
}

static char tcs_buf[TAG_MAXLEN + 32];
static char fn_buf[MAX_PATH];
static char sub_buf[2 * TAG_MAXLEN + 8];
static uint32_t uniqbuf[8192];

/* one tag of the entry the search stands on; "<Untagged>" counts as none */
static bool entry_tag(struct tagcache_search *tcs, int tag, char *buf, long n)
{
    return tcs->idx_id >= 0 && rb->tagcache_retrieve(tcs, tcs->idx_id, tag, buf, n)
           && buf[0] && buf[0] != '<';
}

/* unique tags point at no track, so the albums' artists come from a pass
   over the tracks: the first track found of each album names its artist */
static void album_artists(struct column *c)
{
    struct tagcache_search tcs;
    int left = c->count;
    if (!left || !rb->tagcache_search(&tcs, tag_title))
        return;
    while (left && rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!entry_tag(&tcs, tag_album, fn_buf, sizeof(fn_buf)))
            continue;
        int lo = 0, hi = c->count - 1, k = -1;     /* the list is sorted by name */
        while (lo <= hi)
        {
            int m = (lo + hi) / 2, r = rb->strcasecmp(fn_buf, c->items[m].name);
            if (!r) { k = m; break; }
            if (r < 0) hi = m - 1; else lo = m + 1;
        }
        if (k < 0 || c->items[k].sub)
            continue;
        if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
            || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
            c->items[k].sub = arena_str(c->ar, sub_buf);
        if (!c->items[k].sub)
            c->items[k].sub = "";
        left--;
    }
    rb->tagcache_search_finish(&tcs);
}

static uint32_t name_key(const char *s);

/* items grow from the arena start, strings from its end */
static bool load_tags(struct column *c)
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
    /* the second line: whose album, and for a genre's tracks which album;
       an artist's tracks, which only a menu loads, go album by album too */
    bool all_albums = c->kind == K_ALBUMS && !c->nfilt;
    bool genre_tracks = c->kind == K_TRACKS && c->nfilt
                        && (c->filt_tag[0] == tag_genre || c->filt_tag[0] == tag_artist);
    c->two = all_albums || genre_tracks;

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
        if (c->kind == K_ALBUMS)
            it->key = name_key(it->name);
        it->seek = tcs.result_seek;
        if (c->kind == K_TRACKS)
        {
            long disc = rb->tagcache_get_numeric(&tcs, tag_discnumber);
            long trk = rb->tagcache_get_numeric(&tcs, tag_tracknumber);
            it->sort = (disc > 0 ? disc : 0) * 1000 + (trk > 0 ? trk : 0);
            if (rb->tagcache_retrieve(&tcs, tcs.idx_id, tag_filename, fn_buf, sizeof(fn_buf)))
            {
                it->file = arena_str(a, fn_buf);
                /* no title tag: the file's name, as Now Playing shows it */
                if (it->file && it->name && !rb->strcmp(it->name, UNTAGGED))
                    it->name = rb->strrchr(it->file, '/') + 1;
            }
        }
        if (genre_tracks)
        {
            int n = entry_tag(&tcs, tag_artist, sub_buf, TAG_MAXLEN) ? (int)rb->strlen(sub_buf) : 0;
            if (n)
                n += rb->strlcpy(sub_buf + n, " \xc2\xb7 ", sizeof(sub_buf) - n);
            if (!entry_tag(&tcs, tag_album, sub_buf + n, sizeof(sub_buf) - n))
                sub_buf[n ? n - 4 : 0] = '\0';
            it->sub = arena_str(a, sub_buf);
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
              genre_tracks ? cmp_genre_track : c->kind == K_TRACKS ? cmp_track : cmp_name);
    if (all_albums)
        album_artists(c);
    return c->count > 0;
}

/* ---------- podcasts ---------- */
/* read as the core's Podcasts screen reads them: the database's files
   under /podcasts; a show is their album, else their folder; an episode is
   under way with a resume position, waiting when never played, and the
   playing one's position is live */
enum { EP_NEW, EP_PROG, EP_DONE };
struct epinfo { int state; long len, at, mtime, last; };
#define POD_SHOWS 64

static struct mp3entry *playing_id3(void);
static uint32_t track_key(const struct mp3entry *id3);

/* database paths carry a volume specifier (/<HDD0>/...), playback paths
   don't */
static const char *db_rel(const char *path)
{
#ifdef HAVE_MULTIVOLUME
    rb->path_strip_volume(path, &path, false);
#endif
    return path;
}

static bool is_episode(const char *path)
{
    return !rb->strncasecmp(db_rel(path), "/podcasts/", 10);
}

/* episodes marked played or unplayed this session: the database takes
   the writes when the disk next idles, reading it back before that gives
   the old state. The marks stand in until the episode plays again. */
#define EP_MARKS 64     /* a book's files, all at once */
static struct { int idx; bool played; } ep_marks[EP_MARKS];
static int ep_nmarks;

static int ep_mark_find(int idx)
{
    for (int i = 0; i < MIN(ep_nmarks, EP_MARKS); i++)
        if (ep_marks[i].idx == idx)
            return i;
    return -1;
}

static void ep_read(struct tagcache_search *tcs, const char *path,
                    const struct mp3entry *cur, struct epinfo *e)
{
    long offset = rb->tagcache_get_numeric(tcs, tag_lastoffset);
    e->at = rb->tagcache_get_numeric(tcs, tag_lastelapsed);
    e->last = rb->tagcache_get_numeric(tcs, tag_lastplayed);
    e->mtime = rb->tagcache_get_numeric(tcs, tag_mtime);
    e->len = rb->tagcache_get_numeric(tcs, tag_length);
    bool live = cur && !rb->strcasecmp(db_rel(cur->path), db_rel(path));
    /* the playing episode marked played shows played while it plays on */
    bool marked = live && tcs->idx_id == rb->tagtree_marked_played();
    int m = ep_mark_find(tcs->idx_id);
    if (m >= 0 && live && !marked)
    {
        ep_marks[m].idx = -1;       /* heard again: playback has the say */
        m = -1;
    }
    if (m >= 0 || marked)
    {
        e->at = 0;
        e->state = marked || ep_marks[m].played ? EP_DONE : EP_NEW;
        return;
    }
    if (live)
    {
        e->at = cur->elapsed;
        offset = 1;             /* under way, even in its first second */
        e->last = LONG_MAX;
    }
    e->state = e->at > 0 || offset > 0 ? EP_PROG
             : rb->tagcache_get_numeric(tcs, tag_playcount) > 0 ? EP_DONE : EP_NEW;
}

/* shows' and episodes' covers are looked for in their own order: keys of
   their own, apart from the albums' */
static uint32_t pod_key(uint32_t k, uint32_t salt)
{
    k = (k ^ salt * 0x9e3779b1u) * 16777619u;
    return k ? k : 1;
}
static uint32_t ep_key(const char *path) { return pod_key(name_key(db_rel(path)), 2); }

/* the show's name in buf; its key, which is its cover's too */
static uint32_t ep_show(struct tagcache_search *tcs, const char *path, char *buf, size_t n)
{
    if (entry_tag(tcs, tag_album, buf, n))
        return pod_key(name_key(buf), 1);
    char dir[MAX_PATH];
    rb->strlcpy(dir, db_rel(path), sizeof(dir));
    *rb->strrchr(dir, '/') = '\0';
    rb->strlcpy(buf, rb->strrchr(dir, '/') + 1, n);
    return pod_key(name_key(dir) ^ 0x80000000u, 1);
}

static bool is_book_file(const char *path);
static uint32_t book_of(const char *path, const char *album, char *buf, size_t n);

/* a track's cover key and, for an episode, its show's, which stands in
   when the episode embeds none; a book's file, its book's, as the books'
   list has it: not its album's, which another edition may share */
static void track_cover(const struct mp3entry *id3, uint32_t *key, uint32_t *show)
{
    *show = 0;
    if (is_book_file(id3->path))
    {
        char title[8];
        *key = book_of(id3->path, id3->album, title, sizeof(title));
        return;
    }
    if (!is_episode(id3->path))
    {
        *key = track_key(id3);
        return;
    }
    *key = ep_key(id3->path);
    uint32_t k = name_key(id3->album);
    if (k)
    {
        *show = pod_key(k, 1);
        return;
    }
    char dir[MAX_PATH];
    rb->strlcpy(dir, db_rel(id3->path), sizeof(dir));
    char *sl = rb->strrchr(dir, '/');
    if (sl)
        *sl = '\0';
    *show = pod_key(name_key(dir) ^ 0x80000000u, 1);
}

/* newest first: shows by their latest episode, episodes by date or, those
   under way, by when they were heard */
static int cmp_newest(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    return x->seek != y->seek ? (y->seek > x->seek ? 1 : -1) : rb->strcasecmp(x->name, y->name);
}

static int32_t clamp32(long v) { return v > INT32_MAX ? INT32_MAX : (int32_t)v; }

/* the shows, led by the episodes under way when there are any, under the
   cover of the one heard last */
static int shows_unread;
static bool load_shows(struct column *c)
{
    static short unread[POD_SHOWS], total[POD_SHOWS];
    long ip_last = LONG_MIN;
    int ip_show = 0;
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    char buf[48];
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    if (!arena_items(a, 1) || !rb->tagcache_search(&tcs, tag_filename))
        return false;
    int n = 1, prog = 0;            /* row 0: those under way */
    shows_unread = 0;
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!is_episode(tcs_buf))
            continue;
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        prog += e.state == EP_PROG;
        uint32_t key = ep_show(&tcs, tcs_buf, sub_buf, sizeof(sub_buf));
        int k = 1;
        while (k < n && c->items[k].key != key)
            k++;
        if (k == n)
        {
            struct item *it = n <= POD_SHOWS ? arena_items(a, 1) : NULL;
            if (!it)
                continue;
            rb->memset(it, 0, sizeof(*it));
            it->name = arena_str(a, sub_buf);
            it->file = arena_str(a, tcs_buf);
            it->key = key;
            it->sort = k - 1;
            it->seek = INT32_MIN;
            unread[k - 1] = total[k - 1] = 0;
            if (!it->name || !it->file)
            {
                a->items_used -= sizeof(struct item);
                continue;
            }
            n++;
        }
        struct item *it = &c->items[k];
        it->seek = MAX(it->seek, clamp32(e.mtime));
        unread[it->sort] += e.state == EP_NEW;
        total[it->sort]++;
        shows_unread += e.state == EP_NEW;
        if (e.state == EP_PROG && e.last > ip_last)
        {
            ip_last = e.last;
            ip_show = k;
        }
    }
    rb->tagcache_search_finish(&tcs);
    for (int k = 1; k < n; k++)
    {
        struct item *it = &c->items[k];
        int u = unread[it->sort], t = total[it->sort];
        if (u)
            rb->snprintf(buf, sizeof(buf), "%d unplayed", u);
        else
            rb->snprintf(buf, sizeof(buf), "%d episode%s", t, t == 1 ? "" : "s");
        it->sub = arena_str(a, buf);
    }
    struct item *ip = &c->items[0];
    rb->memset(ip, 0, sizeof(*ip));
    if (prog)
    {
        ip->key = c->items[ip_show].key;
        ip->file = c->items[ip_show].file;
        ip->sort = -1;                  /* not a show */
    }
    rb->qsort(c->items + 1, n - 1, sizeof(struct item), cmp_newest);
    if (prog)
    {
        ip->name = "In Progress";
        rb->snprintf(buf, sizeof(buf), "%d episode%s", prog, prog == 1 ? "" : "s");
        ip->sub = arena_str(a, buf);
        c->count = n;
    }
    else
    {
        rb->memmove(c->items, c->items + 1, (n - 1) * sizeof(struct item));
        a->items_used -= sizeof(struct item);
        c->count = n - 1;
    }
    return c->count > 0;
}

/* a show's episodes, or (show 0) those under way across the shows */
static bool load_episodes(struct column *c)
{
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    char buf[96];
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    if (!rb->tagcache_search(&tcs, tag_filename))
        return false;
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!is_episode(tcs_buf))
            continue;
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        uint32_t key = ep_show(&tcs, tcs_buf, sub_buf, sizeof(sub_buf));
        if (c->show ? key != c->show : e.state != EP_PROG)
            continue;
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        it->file = arena_str(a, tcs_buf);
        it->name = entry_tag(&tcs, tag_title, fn_buf, sizeof(fn_buf))
                   ? arena_str(a, fn_buf) : it->file ? rb->strrchr(it->file, '/') + 1 : NULL;
        it->key = key;
        it->sort = e.state;
        it->idx = tcs.idx_id;
        it->len = clamp32(e.len);
        it->at = clamp32(e.at);
        it->seek = clamp32(c->show ? e.mtime : e.last);
        /* under way: how long is left; across the shows, whose it is */
        int m = 0;
        if (!c->show)
            m = rb->snprintf(buf, sizeof(buf), "%s \xc2\xb7 ", sub_buf);
        m = MIN(m, (int)sizeof(buf) - 1);
        if (e.state == EP_PROG)
            rb->snprintf(buf + m, sizeof(buf) - m, "%ld min left",
                         (MAX(0, e.len - e.at) + 59999) / 60000);
        else if (e.state == EP_DONE)
            rb->snprintf(buf + m, sizeof(buf) - m, "Played");
        else
            rb->snprintf(buf + m, sizeof(buf) - m, "%ld min", (e.len + 59999) / 60000);
        it->sub = arena_str(a, buf);
        if (!it->name || !it->file || !it->sub)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        c->count++;
    }
    rb->tagcache_search_finish(&tcs);
    rb->qsort(c->items, c->count, sizeof(struct item), cmp_newest);
    return c->count > 0;
}

/* ---------- audiobooks ---------- */
/* the database's files under /audiobooks. A book is their album, else
   their folder; an .m4b is a book of its own whatever its album, so is a
   file without one right in /audiobooks. Its chapters are its files in
   track order or, for a book of one file, the chapters the file holds,
   embedded or in a .cue beside it, as playback reads them. Chapters and
   books are under way, waiting or played as episodes are. */
#define BOOKS_MAX 64
#define SKIP_THRESH 3000    /* ms into a chapter, a skip back restarts it */

/* the chapters of the book playing or last started, which Now Playing
   names and skips between */
static struct column bcol;
static char bk_mem[32 * 1024] __attribute__((aligned(16)));
static struct arena barena = { bk_mem, sizeof(bk_mem), 0, 0 };

static bool is_book_file(const char *path)
{
    return !rb->strncasecmp(db_rel(path), "/audiobooks/", 12);
}

static bool is_m4b(const char *path)
{
    const char *dot = rb->strrchr(path, '.');
    return dot && !rb->strcasecmp(dot, ".m4b");
}

/* a file's book: its key, which is its cover's too, and its title in buf */
static uint32_t book_of(const char *path, const char *album, char *buf, size_t n)
{
    char dir[MAX_PATH];
    path = db_rel(path);
    rb->strlcpy(dir, path, sizeof(dir));
    char *sl = rb->strrchr(dir, '/');
    *sl = '\0';
    bool tagged = album && album[0];
    bool own = is_m4b(path) || (!tagged && !rb->strcasecmp(dir, "/audiobooks"));
    if (tagged)
        rb->strlcpy(buf, album, n);
    else if (own)
    {
        rb->strlcpy(buf, sl + 1, n);
        char *dot = rb->strrchr(buf, '.');
        if (dot && dot != buf)
            *dot = '\0';
    }
    else
        rb->strlcpy(buf, rb->strrchr(dir, '/') + 1, n);
    if (own)
        return pod_key(name_key(path), 4);
    if (tagged)
        return pod_key(name_key(album), 3);
    return pod_key(name_key(dir) ^ 0x80000000u, 3);
}

/* "3 h 22 min", "3 h", "45 min": minutes rounded up */
static void dur_str(char *buf, size_t n, long ms)
{
    long m = (MAX(0, ms) + 59999) / 60000;
    if (m < 60)
        rb->snprintf(buf, n, "%ld min", m);
    else if (m % 60)
        rb->snprintf(buf, n, "%ld h %ld min", m / 60, m % 60);
    else
        rb->snprintf(buf, n, "%ld h", m / 60);
}

/* under way first, the one heard last on top, then by title */
static int cmp_books(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    int px = x->sort == EP_PROG, py = y->sort == EP_PROG;
    if (px != py)
        return py - px;
    if (px && x->seek != y->seek)
        return y->seek > x->seek ? 1 : -1;
    return rb->strcasecmp(x->name, y->name);
}

/* the books, each with how long is left of how long it is; under way
   when some of it was heard and some not to its end */
static bool load_books(struct column *c)
{
    static unsigned char heard[BOOKS_MAX];  /* bit 0: a file heard, 1: one not played */
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    if (!rb->tagcache_search(&tcs, tag_filename))
        return false;
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!is_book_file(tcs_buf))
            continue;
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        const char *alb = entry_tag(&tcs, tag_album, sub_buf, sizeof(sub_buf)) ? sub_buf : NULL;
        uint32_t key = book_of(tcs_buf, alb, fn_buf, sizeof(fn_buf));
        int k = 0;
        while (k < c->count && c->items[k].key != key)
            k++;
        if (k == c->count)
        {
            struct item *it = k < BOOKS_MAX ? arena_items(a, 1) : NULL;
            if (!it)
                continue;
            rb->memset(it, 0, sizeof(*it));
            it->name = arena_str(a, fn_buf);
            it->file = arena_str(a, tcs_buf);
            if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
                it->sub = arena_str(a, sub_buf);
            it->key = key;
            it->seek = INT32_MIN;
            heard[k] = 0;
            if (!it->name || !it->file)
            {
                a->items_used -= sizeof(struct item);
                continue;
            }
            c->count++;
        }
        struct item *it = &c->items[k];
        long left = e.state == EP_DONE ? 0 : e.state == EP_PROG ? MAX(0, e.len - e.at) : e.len;
        it->len = clamp32((long)it->len + left);
        it->at = clamp32((long)it->at + e.len);
        heard[k] |= (e.state != EP_NEW) | (e.state != EP_DONE) << 1;
        if (e.state != EP_NEW)
            it->seek = MAX(it->seek, clamp32(e.last));
    }
    rb->tagcache_search_finish(&tcs);
    for (int k = 0; k < c->count; k++)
        c->items[k].sort = !(heard[k] & 1) ? EP_NEW : !(heard[k] & 2) ? EP_DONE : EP_PROG;
    rb->qsort(c->items, c->count, sizeof(struct item), cmp_books);
    return c->count > 0;
}

/* names with their numbers compared as numbers: "(3)" before "(10)" */
static int nat_cmp(const char *a, const char *b)
{
#define IS_DIGIT(ch) ((ch) >= '0' && (ch) <= '9')
#define LOWER(ch) ((ch) >= 'A' && (ch) <= 'Z' ? (ch) | 0x20 : (ch))
    while (*a && *b)
    {
        if (IS_DIGIT(*a) && IS_DIGIT(*b))
        {
            while (*a == '0') a++;
            while (*b == '0') b++;
            int la = 0, lb = 0;
            while (IS_DIGIT(a[la])) la++;
            while (IS_DIGIT(b[lb])) lb++;
            if (la != lb)
                return la - lb;
            int r = rb->strncmp(a, b, la);
            if (r)
                return r;
            a += la;
            b += lb;
            continue;
        }
        int ca = LOWER((unsigned char)*a), cb = LOWER((unsigned char)*b);
        if (ca != cb)
            return ca - cb;
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
#undef IS_DIGIT
#undef LOWER
}

/* by disc and track, held in seek until sorted, then by file name */
static int cmp_chapters(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    if (x->seek != y->seek)
        return x->seek < y->seek ? -1 : 1;
    return nat_cmp(rb->strrchr(x->file, '/') + 1, rb->strrchr(y->file, '/') + 1);
}

/* a book of one file: the chapters it holds in its row's place, the
   file's state cut at them. Without two chapters, the row stays. */
static void file_chapters(struct column *c)
{
    static struct mp3entry id3;
    static struct cuesheet cue;
    struct cuesheet_file cf;
    struct item one = c->items[0];
    int fd = rb->open(one.file, O_RDONLY);
    if (fd < 0)
        return;
    bool ok = rb->get_metadata(&id3, fd, one.file);
    rb->close(fd);
    if (!ok || !rb->look_for_cuesheet_file(&id3, &cf) || !rb->parse_cuesheet(&cf, &cue)
        || cue.track_count < 2 || !arena_items(c->ar, cue.track_count - 1))
        return;
    long flen = one.len > 0 ? one.len : (long)id3.length;
    char buf[24];
    c->count = cue.track_count;
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        long start = cue.tracks[i].offset;
        long end = i + 1 < c->count ? (long)cue.tracks[i + 1].offset : flen;
        *it = one;
        it->seek = clamp32(start);
        it->len = clamp32(MAX(0, end - start));
        const char *t = cue_str(&cue, cue.tracks[i].title);
        if (!t[0])
        {
            rb->snprintf(buf, sizeof(buf), "Chapter %d", i + 1);
            t = buf;
        }
        it->name = arena_str(c->ar, t);
        if (!it->name)
            it->name = "?";
        it->sort = one.sort != EP_PROG ? one.sort
                 : one.at >= end ? EP_DONE : one.at >= start ? EP_PROG : EP_NEW;
        it->at = it->sort == EP_PROG ? clamp32(one.at - start) : 0;
    }
}

/* the chapters of book c->show, its title and author */
static bool load_chapters(struct column *c)
{
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    char buf[24];
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    c->title = c->author = NULL;
    if (!rb->tagcache_search(&tcs, tag_filename))
        return false;
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!is_book_file(tcs_buf))
            continue;
        const char *alb = entry_tag(&tcs, tag_album, sub_buf, sizeof(sub_buf)) ? sub_buf : NULL;
        if (book_of(tcs_buf, alb, fn_buf, sizeof(fn_buf)) != c->show)
            continue;
        if (!c->title)
        {
            c->title = arena_str(a, fn_buf);
            if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
                c->author = arena_str(a, sub_buf);
        }
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        it->file = arena_str(a, tcs_buf);
        it->name = entry_tag(&tcs, tag_title, fn_buf, sizeof(fn_buf))
                   ? arena_str(a, fn_buf) : it->file ? rb->strrchr(it->file, '/') + 1 : NULL;
        long disc = rb->tagcache_get_numeric(&tcs, tag_discnumber);
        long trk = rb->tagcache_get_numeric(&tcs, tag_tracknumber);
        it->seek = (disc > 0 ? disc : 0) * 1000 + (trk > 0 ? trk : 0);
        it->key = c->show;
        it->sort = e.state;
        it->len = clamp32(e.len);
        it->at = clamp32(e.at);
        it->idx = e.state == EP_NEW ? INT32_MIN : clamp32(e.last);
        if (!it->name || !it->file)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        c->count++;
    }
    rb->tagcache_search_finish(&tcs);
    rb->qsort(c->items, c->count, sizeof(struct item), cmp_chapters);
    for (int i = 0; i < c->count; i++)
        c->items[i].seek = -1;      /* a whole file: no place in it */
    if (c->count == 1)
        file_chapters(c);
    /* files all titled alike, the book's name often: numbered instead */
    bool same = c->count > 1;
    for (int i = 1; same && i < c->count; i++)
        same = !rb->strcmp(c->items[i].name, c->items[0].name);
    for (int i = 0; same && i < c->count; i++)
    {
        rb->snprintf(buf, sizeof(buf), "Chapter %d", i + 1);
        const char *s = arena_str(a, buf);
        if (s)
            c->items[i].name = s;
    }
    return c->count > 0;
}

/* bcol takes book key's chapters */
static void bcol_load(uint32_t key)
{
    rb->memset(&bcol, 0, sizeof(bcol));
    bcol.kind = K_CHAPTERS;
    bcol.ar = &barena;
    bcol.show = key;
    if (!load_chapters(&bcol))
        bcol.count = 0;
}

/* bcol takes a column of chapters, its strings copied */
static void bcol_copy(const struct column *s)
{
    struct arena *a = &barena;
    a->items_used = a->str_used = 0;
    bcol = *s;
    bcol.ar = a;
    bcol.count = 0;
    bcol.items = arena_items(a, s->count);
    if (!bcol.items)
        return;
    bcol.title = s->title ? arena_str(a, s->title) : NULL;
    bcol.author = s->author ? arena_str(a, s->author) : NULL;
    for (int i = 0; i < s->count; i++)
    {
        struct item *it = &bcol.items[i];
        *it = s->items[i];
        it->name = arena_str(a, it->name);
        it->file = i && !rb->strcmp(s->items[i].file, s->items[i - 1].file)
                   ? bcol.items[i - 1].file : arena_str(a, it->file);
        if (!it->name || !it->file)
            break;
        bcol.count++;
    }
}

/* the chapter of c at el ms into the playing file, or -1 when that is
   none of c's */
static int chapter_at(const struct column *c, const struct mp3entry *cur, long el)
{
    if (!cur || !c->count)
        return -1;
    const char *path = db_rel(cur->path);
    if (c->items[0].seek >= 0)
    {
        if (rb->strcasecmp(db_rel(c->items[0].file), path))
            return -1;
        int k = 0;
        while (k + 1 < c->count && c->items[k + 1].seek <= el)
            k++;
        return k;
    }
    for (int k = 0; k < c->count; k++)
        if (!rb->strcasecmp(db_rel(c->items[k].file), path))
            return k;
    return -1;
}

/* c's chapters as playback stands: the playing one under way and, in a
   file of chapters, those before it played and those after waiting. Its
   index, or -1 when none plays */
static int book_live_at(struct column *c, const struct mp3entry *cur)
{
    long el = cur ? (long)cur->elapsed : 0;
    int k = chapter_at(c, cur, el);
    if (k < 0)
        return -1;
    if (c->items[0].seek < 0)
    {
        c->items[k].sort = EP_PROG;
        c->items[k].at = clamp32(el);
        return k;
    }
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        it->sort = i < k ? EP_DONE : i > k ? EP_NEW : EP_PROG;
        it->at = i == k ? clamp32(el - it->seek) : 0;
    }
    return k;
}

static long book_left(const struct column *c)
{
    long left = 0;
    for (int i = 0; i < c->count; i++)
    {
        const struct item *it = &c->items[i];
        left += it->sort == EP_DONE ? 0 : it->sort == EP_PROG ? MAX(0, it->len - it->at) : it->len;
    }
    return left;
}

/* how long a book or a chapter lasts, has left, or that it was heard */
static void left_str(char *buf, size_t n, int state, long ms, bool book)
{
    if (state == EP_DONE)
    {
        rb->strlcpy(buf, book ? "Finished" : "Played", n);
        return;
    }
    dur_str(buf, n, ms);
    if (state == EP_PROG)
        rb->strlcat(buf, " left", n);
}

/* the second line of a row; books and chapters say where they stand,
   which playback moves, so theirs is made as it is drawn */
static const char *row_sub(const struct column *c, const struct item *it, char *buf, size_t n)
{
    if (c->kind == K_CHAPTERS)
    {
        left_str(buf, n, it->sort, it->sort == EP_PROG ? it->len - it->at : it->len, false);
        return buf;
    }
    if (c->kind != K_BOOKS)
        return it->sub;
    int m = 0;
    if (it->sub && it->sub[0])
        m = MIN(rb->snprintf(buf, n, "%s \xc2\xb7 ", it->sub), (int)n - 1);
    left_str(buf + m, n - m, it->sort, it->len, true);
    return buf;
}

/* ---------- playlists ---------- */
/* the .m3u/.m3u8 files of the core's playlist catalog. A playlist's rows
   are its lines as the core counts them, so that row n plays track n of
   the file the core loads; the database names those it has. */
#define PL_TRACKS 2048
#define PL_NEW      (-1)    /* the playlists' first row's sort: New Playlist */
static char pl_file[MAX_PATH];      /* the playlist whose tracks are listed */

static const char *pl_dir(void)
{
    const char *d = rb->global_settings->playlist_catalog_dir;
    return d[0] ? d : "/Playlists";
}

/* their order, once one was moved: their files' names, one a line. Those
   not in it come after those in it, by name. */
#define PL_ORDER    ROCKBOX_DIR "/playlist_order.txt"
#define PL_UNLISTED 0x7fffffff

static bool is_playlist(const char *name)
{
    const char *ext = rb->strrchr(name, '.');
    return ext && (!rb->strcasecmp(ext, ".m3u") || !rb->strcasecmp(ext, ".m3u8"));
}

/* a playlist's lines as the core indexes them: '\n' and '\r' both end
   one, empty ones are none, the UTF-8 BOM is skipped. Long lines are cut. */
struct plreader { int fd, n, at; bool first; char buf[1024]; };

static void pl_open(struct plreader *r, int fd)
{
    r->fd = fd;
    r->n = r->at = 0;
    r->first = true;
}

static bool pl_line(struct plreader *r, char *line, int size)
{
    int len = 0;
    while (1)
    {
        if (r->at >= r->n)
        {
            r->n = rb->read(r->fd, r->buf, sizeof(r->buf));
            r->at = 0;
            if (r->n <= 0)
                break;
        }
        char ch = r->buf[r->at++];
        if (ch == '\n' || ch == '\r')
        {
            if (len)
                break;
            continue;
        }
        if (len < size - 1)
            line[len++] = ch;
    }
    line[len] = '\0';
    bool bom = r->first && !rb->strncmp(line, "\xef\xbb\xbf", 3);
    r->first = false;
    if (bom)
    {
        rb->memmove(line, line + 3, len - 2);
        len -= 3;
        if (!len)
            return pl_line(r, line, size);     /* nothing but the BOM */
    }
    return len > 0;
}

/* a line as a path from the root, the way the core reads it: '\' made
   '/', trailing blanks and a drive dropped, relative to the playlist's
   folder; "." and ".." folded */
static void pl_resolve(const char *dir, char *line, char *out, int size)
{
    char tmp[MAX_PATH];
    int n = rb->strlen(line);
    while (n && (line[n - 1] == ' ' || line[n - 1] == '\t'))
        line[--n] = '\0';
    for (char *p = line; *p; p++)
        if (*p == '\\')
            *p = '/';
    const char *s = line;
    if (((s[0] | 0x20) >= 'a' && (s[0] | 0x20) <= 'z') && s[1] == ':')
        s += 2;
    if (s[0] == '/')
        rb->strlcpy(tmp, s, sizeof(tmp));
    else
        rb->snprintf(tmp, sizeof(tmp), "%s/%s", dir, s);
    int o = 0;
    for (const char *p = tmp; *p; )
    {
        while (*p == '/')
            p++;
        const char *e = p;
        while (*e && *e != '/')
            e++;
        int l = e - p;
        if (l == 2 && p[0] == '.' && p[1] == '.')
            while (o > 0 && out[--o] != '/')
                ;
        else if (l && !(l == 1 && p[0] == '.') && o + 1 + l < size)
        {
            out[o++] = '/';
            rb->memcpy(out + o, p, l);
            o += l;
        }
        p = e;
    }
    if (!o)
        out[o++] = '/';
    out[o] = '\0';
}

/* a track's cover without its album's name: its folder's, as Now
   Playing keys an untagged one */
static uint32_t dir_key(const char *path)
{
    char dir[MAX_PATH];
    rb->strlcpy(dir, path, sizeof(dir));
    char *sl = rb->strrchr(dir, '/');
    if (sl)
        *sl = '\0';
    return name_key(dir) ^ 0x80000000u;
}

/* a path's hash, case folded as FAT names are */
static uint32_t path_hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s)
    {
        unsigned char ch = *s++;
        h = (h ^ (ch >= 'A' && ch <= 'Z' ? ch | 0x20 : ch)) * 16777619u;
    }
    return h;
}

struct plhash { uint32_t h; int i; };
static struct plhash pl_hs[PL_TRACKS];
static int cmp_plhash(const void *a, const void *b)
{
    const struct plhash *x = a, *y = b;
    return x->h < y->h ? -1 : x->h > y->h;
}

/* one pass over the database for the n paths hashed in pl_hs: each one
   found goes to hit() with its entry, a path listed twice twice */
static struct column *db_col;
static void db_pass(int n, const char *(*path)(int), void (*hit)(struct tagcache_search *, int))
{
    rb->qsort(pl_hs, n, sizeof(pl_hs[0]), cmp_plhash);
    struct tagcache_search tcs;
    int left = n;
    if (!left || !rb->tagcache_search(&tcs, tag_filename))
        return;
    while (left && rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        const char *p = db_rel(tcs_buf);
        uint32_t h = path_hash(p);
        int lo = 0, hi = n;
        while (lo < hi)
        {
            int mid = (lo + hi) / 2;
            if (pl_hs[mid].h < h)
                lo = mid + 1;
            else
                hi = mid;
        }
        for (int j = lo; j < n && pl_hs[j].h == h; j++)
        {
            int i = pl_hs[j].i;
            if (i < 0 || rb->strcasecmp(path(i), p))
                continue;
            pl_hs[j].i = -1;
            left--;
            hit(&tcs, i);
        }
    }
    rb->tagcache_search_finish(&tcs);
}

/* the playlists' first two tracks, keyed by album as their rows will be */
static const char *pl_head_path(int i)
{
    const struct item *it = &db_col->items[i >> 1];
    return i & 1 ? it->file2 : it->file;
}

static void pl_head_hit(struct tagcache_search *tcs, int i)
{
    struct item *it = &db_col->items[i >> 1];
    if (entry_tag(tcs, tag_album, sub_buf, sizeof(sub_buf)))
        *(i & 1 ? &it->key2 : &it->key) = name_key(sub_buf);
}

/* the playlist of row it is the file named file */
static bool pl_named(const struct item *it, const char *file)
{
    int n = rb->strlen(it->name);
    return !rb->strncasecmp(file, it->name, n) && file[n] == '.'
           && !rb->strcasecmp(file + n + 1, it->name + n + 1);
}

static int cmp_plorder(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    if (x->sort != y->sort)
        return x->sort < y->sort ? -1 : 1;
    return rb->strcasecmp(x->name, y->name);
}

/* the rows in the order kept, by name without one */
static void pl_order(struct column *c)
{
    static struct plreader r;
    for (int i = 0; i < c->count; i++)
        c->items[i].sort = PL_UNLISTED;
    int fd = rb->open(PL_ORDER, O_RDONLY);
    if (fd >= 0)
    {
        pl_open(&r, fd);
        for (int rank = 0; pl_line(&r, tcs_buf, sizeof(tcs_buf)); rank++)
            for (int i = 0; i < c->count; i++)
                if (c->items[i].sort == PL_UNLISTED && pl_named(&c->items[i], tcs_buf))
                {
                    c->items[i].sort = rank;
                    break;
                }
        rb->close(fd);
    }
    rb->qsort(c->items, c->count, sizeof(struct item), cmp_plorder);
    for (int i = 0; i < c->count; i++)
        c->items[i].sort = 0;
}

/* the order kept: list c's, its row k named file instead, or left out */
static void pl_order_write(const struct column *c, int k, const char *file)
{
    int fd = rb->open(PL_ORDER, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    for (int i = 0; i < c->count; i++)
    {
        const struct item *it = &c->items[i];
        if (it->sort == PL_NEW)
            continue;
        if (i != k)
            rb->fdprintf(fd, "%s.%s\n", it->name, it->name + rb->strlen(it->name) + 1);
        else if (file)
            rb->fdprintf(fd, "%s\n", file);
    }
    rb->close(fd);
}

/* a playlist made: last in the order, when there is one */
static void pl_order_add(const char *name, const char *ext)
{
    int fd = rb->open(PL_ORDER, O_WRONLY | O_APPEND);
    if (fd < 0)
        return;
    rb->fdprintf(fd, "%s.%s\n", name, ext);
    rb->close(fd);
}

static bool pl_rows(struct column *c);

/* New Playlist, then the catalog's playlists */
static bool load_playlists(struct column *c)
{
    bool ok = pl_rows(c);
    struct item *it = arena_items(c->ar, 1);
    if (it)
    {
        rb->memmove(c->items + 1, c->items, c->count * sizeof(struct item));
        rb->memset(c->items, 0, sizeof(struct item));
        c->items[0].name = "New Playlist";
        c->items[0].sort = PL_NEW;
        c->count++;
    }
    return ok || c->count;
}

/* the catalog's playlists, each with its count and the covers of its
   first two tracks. The name is stored "Name\0ext": the file is name +
   '.' + ext. */
static bool pl_rows(struct column *c)
{
    static struct plreader r;
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    const char *pd = pl_dir();
    DIR *dir = rb->opendir(pd);
    if (!dir)
        return false;
    struct dirent *de;
    while ((de = rb->readdir(dir)))
    {
        if (!is_playlist((char *)de->d_name))
            continue;
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        char *name = (char *)arena_str(a, (char *)de->d_name);
        if (!name)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        *rb->strrchr(name, '.') = '\0';
        it->name = name;
        c->count++;
    }
    rb->closedir(dir);
    pl_order(c);
    char buf[32];
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        const char *ext = it->name + rb->strlen(it->name) + 1;
        rb->snprintf(fn_buf, sizeof(fn_buf), "%s%s%s.%s", pd,
                     pd[rb->strlen(pd) - 1] == '/' ? "" : "/", it->name, ext);
        int n = 0;
        int fd = rb->open(fn_buf, O_RDONLY);
        if (fd >= 0)
        {
            rb->strlcpy(sub_buf, fn_buf, sizeof(sub_buf));
            *rb->strrchr(sub_buf, '/') = '\0';
            pl_open(&r, fd);
            while (pl_line(&r, tcs_buf, sizeof(tcs_buf)))
            {
                if (tcs_buf[0] == '#')
                    continue;
                if (n++ < 2)
                {
                    pl_resolve(sub_buf, tcs_buf, fn_buf, sizeof(fn_buf));
                    const char *f = arena_str(a, fn_buf);
                    *(n == 1 ? &it->file : &it->file2) = f;
                    *(n == 1 ? &it->key : &it->key2) = f ? dir_key(f) : 0;
                }
            }
            rb->close(fd);
        }
        rb->snprintf(buf, sizeof(buf), "%d track%s", n, n == 1 ? "" : "s");
        it->sub = arena_str(a, buf);
    }
    int nh = 0;
    for (int i = 0; i < c->count && nh + 2 <= PL_TRACKS; i++)
    {
        const struct item *it = &c->items[i];
        if (it->file)
            pl_hs[nh++] = (struct plhash){ path_hash(it->file), 2 * i };
        if (it->file2)
            pl_hs[nh++] = (struct plhash){ path_hash(it->file2), 2 * i + 1 };
    }
    db_col = c;
    db_pass(nh, pl_head_path, pl_head_hit);
    return c->count > 0;
}

/* a playlist's track named from its entry */
static const char *pltrack_path(int i) { return db_col->items[i].file; }

static void pltrack_hit(struct tagcache_search *tcs, int i)
{
    struct item *it = &db_col->items[i];
    struct arena *a = db_col->ar;
    if (entry_tag(tcs, tag_title, sub_buf, sizeof(sub_buf)))
        it->name = arena_str(a, sub_buf) ?: it->name;
    if (entry_tag(tcs, tag_artist, sub_buf, sizeof(sub_buf)))
        it->sub = arena_str(a, sub_buf);
    if (entry_tag(tcs, tag_album, sub_buf, sizeof(sub_buf)))
        it->key = name_key(sub_buf);
}

/* the open playlist's tracks in its order; one pass over the database
   names them, the file's name standing in for the others */
static bool load_pltracks(struct column *c)
{
    static struct plreader r;
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    int fd = rb->open(pl_file, O_RDONLY);
    if (fd < 0)
        return false;
    char dir[MAX_PATH];
    rb->strlcpy(dir, pl_file, sizeof(dir));
    *rb->strrchr(dir, '/') = '\0';
    pl_open(&r, fd);
    while (c->count < PL_TRACKS && pl_line(&r, tcs_buf, sizeof(tcs_buf)))
    {
        if (tcs_buf[0] == '#')
            continue;
        pl_resolve(dir, tcs_buf, fn_buf, sizeof(fn_buf));
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        it->file = arena_str(a, fn_buf);
        if (!it->file)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        it->name = rb->strrchr(it->file, '/') + 1;
        it->key = dir_key(it->file);
        it->idx = c->count;     /* its place in the file, kept when moved */
        pl_hs[c->count] = (struct plhash){ path_hash(it->file), c->count };
        c->count++;
    }
    rb->close(fd);
    db_col = c;
    db_pass(c->count, pltrack_path, pltrack_hit);
    return c->count > 0;
}

/* the art loader prefetches from the list on screen: not while it is
   half built, which it is while the database reads yield */
static bool load_column(struct column *c)
{
    cols_busy = true;
    bool ok = c->kind == K_SHOWS ? load_shows(c)
            : c->kind == K_EPISODES ? load_episodes(c)
            : c->kind == K_BOOKS ? load_books(c)
            : c->kind == K_CHAPTERS ? load_chapters(c)
            : c->kind == K_PLAYLISTS ? load_playlists(c)
            : c->kind == K_PLTRACKS ? load_pltracks(c) : load_tags(c);
    cols_busy = false;
    return ok;
}

/* ---------- settings ---------- */
static const char *prow_label(const struct prow *p)
{
    return p->text ? p->text : (const char *)rb->str(p->lang);
}

static bool set_is(const struct settings_list *s, uint32_t f) { return (s->flags & f) == f; }
/* int and sound settings slide; bools switch; the rest show their value */
static bool set_slides(const struct settings_list *s)
{
    return set_is(s, F_INT_SETTING) || set_is(s, F_T_SOUND);
}

static bool row_slides(const struct prow *p, const struct settings_list *s)
{
    return p->kind == P_SETTING && !p->steps && set_slides(s);
}

static bool panel_slider(const struct column *c, int k)
{
    return c->kind == K_PANEL && row_slides(&c->ps->rows[k], c->ps->set[k]);
}

/* ---------- rows ---------- */
static bool row_is_header(const struct column *c, int k)
{
    return (c->kind == K_PANEL && c->ps->rows[k].kind == P_HEADER)
           || (c->kind == K_MENU && c->items[k].sort == MA_SEP);
}

/* a menu's rows with a value under their label are two lines high */
static bool menu_tall(const struct column *c, int k)
{
    return c->kind == K_MENU && (c->items[k].sort == MA_PAUSE || c->items[k].sort == MA_RATING);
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

/* albums, shows, the episodes under way, books and playlists with their
   tracks lead their rows with their cover: two-line rows, whether they
   have a detail */
static bool thumbs_in(const struct column *c)
{
    return c->kind == K_ALBUMS || c->kind == K_SHOWS || (c->kind == K_EPISODES && !c->show)
           || c->kind == K_PLAYLISTS || c->kind == K_PLTRACKS || c->kind == K_BOOKS;
}
static bool tall_rows(const struct column *c) { return c->two || thumbs_in(c); }
static int row_base(const struct column *c) { return tall_rows(c) ? ROW2_H : ROW_H; }
static int row_sel(const struct column *c) { return tall_rows(c) ? ROW2_SEL_H : ROW_SEL_H; }

/* the selected height of row k */
static int row_sel_k(const struct column *c, int k)
{
    return menu_tall(c, k) ? ROW2_SEL_H : row_sel(c);
}

static int row_h(const struct column *c, int k)
{
    if (row_is_header(c, k))
        return c->kind == K_MENU ? MENU_SEP_H : HEADER_H;
    int o = row_open(c, k);
    int base = menu_tall(c, k) ? ROW2_H : row_base(c);
    int h = base + (row_sel_k(c, k) - base) * o / 256;
    if (k == c->sel && panel_slider(c, k))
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

/* ---------- album art ---------- */
/* A cover is decoded once, by a background thread, to a 140 px square and a
   32 px thumbnail; both go to a cache on disk, so later visits only read
   them back. The thread runs between frames: Rockbox's JPEG decoder and
   scaler yield after every row of blocks, so a decode only ever takes a
   slice of a frame. Keys are the album's name; "<Untagged>" has none. */
#define ART_S       140
#define THUMB_S     32
#define THUMB_GAP   8
#define STACK_BX    3       /* a playlist's second cover, under its first */
#define STACK_BY    2
#define STACK_DW    6       /* the stack is that much wider */
#define STACK_DH    5       /* and taller */
#define EP_W        28          /* an episode's state, at its row's end */
#define ART_PX      (ART_S * ART_S)
#define THUMB_PX    (THUMB_S * THUMB_S)
#define ART_DIR     ROCKBOX_DIR "/covers"
#define ART_IDX     ART_DIR "/art.idx"
#define ART_BIG     ART_DIR "/art140.dat"
#define ART_THUMB   ART_DIR "/art32.dat"
#define ART_MAGIC   0x4d415254ul        /* "MART" */
#define ART_VERSION 2
#define IDX_MAX     4096
#define THUMB_SLOTS 96
#define BIG_SLOTS   3
#define WANT_THUMBS 12
#define PREFETCH    40      /* rows each side of the selection; < THUMB_SLOTS / 2 */
#define ART_SCRATCH (256 * 1024)
/* home's cover fills the panel's height: one cover at that size, the
   playing track's, decoded on its own and kept in a one-entry file */
#define HERO_S      LCD_HEIGHT
#define HERO_PX     (HERO_S * HERO_S)
#define ART_HERO    ART_DIR "/hero.dat"
#define T_ART_FADE  150     /* ms, a cover that arrives fades in */

struct idxhdr { uint32_t magic, version, big, thumb; };
/* v: slot << 1 | has art; sig: the source the cover came from, its file
   and size. In RAM, v's top bit says the source was looked at again this
   session; a key with no cover is held there only, and in the file a
   later entry stands over an earlier one, a key's with no art drops it. */
struct idxent { uint32_t key, v, sig; };
#define IDX_CHECKED 0x80000000u
#define IDX_SLOT(v) ((int)(((v) & ~IDX_CHECKED) >> 1))
struct artslot { uint32_t key; unsigned long t, used; };
/* where a cover is looked for: as the album art setting says; a show's,
   its folder's image file first, then the first of its episodes that
   embeds one; an episode's, only what it embeds */
enum { AH_SETTING, AH_SHOW, AH_EPISODE };
struct artwant { uint32_t key; int32_t seek; const char *path; int how; };

static struct idxent *aidx;             /* sorted by key */
static int aidx_n, art_slots;
static fb_data *thumb_px, *big_px, *art_tmp, *thumb_tmp;
static fb_data *scaled_px;      /* the last cover scaled at rest */
static uint32_t scaled_key;     /* whose */
static fb_data *hero_px;
static struct artslot hero;             /* key 0: nothing in hero_px */
static struct artwant want_hero;
static bool hero_wanted;
static uint32_t hero_none;              /* the last key that had no cover */
static char *art_scratch;
static struct artslot thumbs[THUMB_SLOTS], bigs[BIG_SLOTS];
static unsigned long art_frame = 16;    /* frames drawn, for the LRU */
static unsigned long art_arrival;       /* when the last cover came in */
static struct artwant want_big[2], want_th[WANT_THUMBS];
static int n_want_big, n_want_th;
static bool art_idle, art_poked, art_quit;
static struct event_queue art_q;
static unsigned int art_tid;
static long art_stack[0x4000 / sizeof(long)];
static int art_fd_idx = -1, art_fd_big = -1, art_fd_th = -1;
static struct mp3entry art_id3;
static char art_path[MAX_PATH], art_img[MAX_PATH];
static struct {
    int dec, none, rd;
    unsigned long dec_max, dec_sum, rd_max, rd_sum;
} ast;

static uint32_t name_key(const char *s)
{
    if (!s || !s[0] || !rb->strcmp(s, UNTAGGED))
        return 0;
    uint32_t h = 2166136261u;           /* FNV-1a */
    while (*s)
        h = (h ^ (unsigned char)*s++) * 16777619u;
    return h ? h : 1;
}

/* the playing track's cover: its album, or its folder when untagged */
static uint32_t track_key(const struct mp3entry *id3)
{
    uint32_t k = name_key(id3->album);
    if (k || !id3->path[0])
        return k;
    char dir[MAX_PATH];
    rb->strlcpy(dir, id3->path, sizeof(dir));
    char *sl = rb->strrchr(dir, '/');
    if (sl)
        *sl = '\0';
    return name_key(dir) ^ 0x80000000u;
}

static int idx_find(uint32_t key)
{
    int lo = 0, hi = aidx_n - 1;
    while (lo <= hi)
    {
        int m = (lo + hi) / 2;
        if (aidx[m].key == key)
            return m;
        if (aidx[m].key < key) lo = m + 1; else hi = m - 1;
    }
    return -1;
}

/* key's entry set, added when it has none */
static void idx_set(uint32_t key, uint32_t v, uint32_t sig)
{
    int i = idx_find(key);
    if (i < 0)
    {
        if (aidx_n >= IDX_MAX)
            return;
        int lo = 0, hi = aidx_n;
        while (lo < hi)
        {
            int m = (lo + hi) / 2;
            if (aidx[m].key < key) lo = m + 1; else hi = m;
        }
        rb->memmove(&aidx[lo + 1], &aidx[lo], (aidx_n - lo) * sizeof(aidx[0]));
        aidx_n++;
        i = lo;
    }
    aidx[i] = (struct idxent){ key, v, sig };
}

static void idx_drop(uint32_t key)
{
    int i = idx_find(key);
    if (i < 0)
        return;
    aidx_n--;
    rb->memmove(&aidx[i], &aidx[i + 1], (aidx_n - i) * sizeof(aidx[0]));
}

static bool art_known_none(uint32_t key)
{
    int i = idx_find(key);
    return i >= 0 && !(aidx[i].v & 1);
}

static void art_close(void)
{
    if (art_fd_idx >= 0) rb->close(art_fd_idx);
    if (art_fd_big >= 0) rb->close(art_fd_big);
    if (art_fd_th >= 0) rb->close(art_fd_th);
    art_fd_idx = art_fd_big = art_fd_th = -1;
}

/* the index in RAM; a slot past the end of either data file was never
   completed and is dropped. Another layout starts the cache over. */
static void art_open(void)
{
    struct idxhdr h;
    rb->mkdir(ART_DIR);
    art_fd_idx = rb->open(ART_IDX, O_RDWR);
    art_fd_big = rb->open(ART_BIG, O_RDWR);
    art_fd_th = rb->open(ART_THUMB, O_RDWR);
    if (art_fd_idx < 0 || art_fd_big < 0 || art_fd_th < 0
        || rb->read(art_fd_idx, &h, sizeof(h)) != sizeof(h)
        || h.magic != ART_MAGIC || h.version != ART_VERSION
        || h.big != ART_S || h.thumb != THUMB_S)
    {
        art_close();
        art_fd_idx = rb->open(ART_IDX, O_RDWR | O_CREAT | O_TRUNC, 0666);
        art_fd_big = rb->open(ART_BIG, O_RDWR | O_CREAT | O_TRUNC, 0666);
        art_fd_th = rb->open(ART_THUMB, O_RDWR | O_CREAT | O_TRUNC, 0666);
        h.magic = ART_MAGIC;
        h.version = ART_VERSION;
        h.big = ART_S;
        h.thumb = THUMB_S;
        if (art_fd_idx < 0 || art_fd_big < 0 || art_fd_th < 0
            || rb->write(art_fd_idx, &h, sizeof(h)) != sizeof(h))
            art_close();    /* no cache: covers are decoded on every visit */
        return;
    }
    int nb = rb->lseek(art_fd_big, 0, SEEK_END) / (int)(ART_PX * sizeof(fb_data));
    int nt = rb->lseek(art_fd_th, 0, SEEK_END) / (int)(THUMB_PX * sizeof(fb_data));
    int done = MIN(nb, nt), nread = 0;
    struct idxent e;
    while (rb->read(art_fd_idx, &e, sizeof(e)) == sizeof(e))
    {
        nread++;
        int slot = IDX_SLOT(e.v);
        if (!(e.v & 1))
            idx_drop(e.key);
        else if (slot < done)
        {
            art_slots = MAX(art_slots, slot + 1);
            idx_set(e.key, e.v & ~IDX_CHECKED, e.sig);
        }
    }
    /* appends go after the last whole entry */
    rb->lseek(art_fd_idx, sizeof(h) + nread * sizeof(e), SEEK_SET);
}

/* key's entry set, and written to the cache when save */
static void idx_put(uint32_t key, uint32_t v, uint32_t sig, bool save)
{
    idx_set(key, v, sig);
    if (save && art_fd_idx >= 0)
    {
        struct idxent e = { key, v & ~IDX_CHECKED, sig };
        rb->write(art_fd_idx, &e, sizeof(e));
    }
}

/* a track of the album, into art_path */
static bool art_track(int32_t seek)
{
    struct tagcache_search tcs;
    if (!rb->tagcache_search(&tcs, tag_filename))
        return false;
    rb->tagcache_search_add_filter(&tcs, tag_album, seek);
    bool ok = rb->tagcache_get_next(&tcs, art_path, sizeof(art_path));
    rb->tagcache_search_finish(&tcs);
    return ok;
}

static bool art_embeds(void)
{
    return art_id3.has_embedded_albumart
           && (art_id3.albumart.type & AA_CLEAR_FLAGS_MASK) == AA_TYPE_JPG;
}

/* the first file beside art_path that embeds a cover, into art_path and
   art_id3 */
#define EMB_SCAN 64
static bool art_first_embedded(void)
{
    char *sl = rb->strrchr(art_path, '/');
    if (!sl)
        return false;
    *sl = '\0';
    DIR *dir = rb->opendir(art_path[0] ? art_path : "/");
    *sl = '/';
    if (!dir)
        return false;
    size_t dl = sl + 1 - art_path;
    bool ok = false;
    struct dirent *de;
    for (int n = 0; !ok && n < EMB_SCAN && (de = rb->readdir(dir)); n++)
    {
        if (de->d_name[0] == '.' || (rb->dir_get_info(dir, de).attribute & ATTR_DIRECTORY))
            continue;
        rb->strlcpy(art_path + dl, (const char *)de->d_name, sizeof(art_path) - dl);
        ok = rb->get_metadata(&art_id3, -1, art_path) && art_embeds();
    }
    rb->closedir(dir);
    return ok;
}

/* the source art_decode came to first, 0: none. A cover replaced has
   another size, nearly always: the file's for an image, the picture's for
   one embedded, which moves the audio after it too. */
static uint32_t art_sig;

static uint32_t src_sig(const char *path, uint32_t a, uint32_t b)
{
    uint32_t h = name_key(path) ^ a * 2654435761u ^ b * 40503u;
    return h ? h : 1;
}

/* the cover of art_path, scaled to fit an s px square and centred on the
   surface colour in dst; without dst, only where it is, in art_sig.
   AH_SETTING: embedded or in a file, in the order the album art setting
   prefers, files only when it is off (as PictureFlow does); AH_SHOW and
   AH_EPISODE: see their enum */
static bool art_decode(int s, fb_data *dst, int how)
{
    art_sig = 0;
    if (!rb->get_metadata(&art_id3, -1, art_path))
        return false;
    int pref = how == AH_SHOW ? AA_PREFER_IMAGE_FILE
             : how == AH_EPISODE ? AA_PREFER_EMBEDDED : rb->global_settings->album_art;
    bool emb = art_embeds();
    const int fmt = FORMAT_NATIVE | FORMAT_RESIZE | FORMAT_KEEP_ASPECT;
    struct bitmap bm;
    int ret = -1;
    for (int pass = 0; pass < 3 && ret <= 0; pass++)
    {
        bm.width = bm.height = s;
        bm.data = (unsigned char *)art_scratch;
        /* a show without an image file: the first episode that embeds one */
        if (pass == 2 && how == AH_SHOW && !emb)
            emb = art_first_embedded();
        if (pass != 1)
        {
            /* embedded: first when preferred, last when files are */
            if (!emb || pref != (pass == 0 ? AA_PREFER_EMBEDDED : AA_PREFER_IMAGE_FILE))
                continue;
            if (!art_sig)
                art_sig = src_sig(art_path, art_id3.albumart.pos, art_id3.albumart.size);
            if (!dst)
                return true;
            int fd = rb->open(art_path, O_RDONLY);
            if (fd < 0)
                continue;
            rb->lseek(fd, art_id3.albumart.pos, SEEK_SET);
            ret = rb->clip_jpeg_fd(fd, art_id3.albumart.type, art_id3.albumart.size,
                                   &bm, ART_SCRATCH, fmt, NULL);
            rb->close(fd);
        }
        else if (how != AH_EPISODE
                 && rb->search_albumart_files(&art_id3, ":", art_img, sizeof(art_img)))
        {
            if (!art_sig)
            {
                int fd = rb->open(art_img, O_RDONLY);
                art_sig = src_sig(art_img, fd >= 0 ? (uint32_t)rb->ffilesize(fd) : 0, 0);
                if (fd >= 0)
                    rb->close(fd);
            }
            if (!dst)
                return true;
            const char *ext = rb->strrchr(art_img, '.');
            if (ext && !rb->strcasecmp(ext, ".bmp"))
                ret = rb->read_bmp_file(art_img, &bm, ART_SCRATCH, fmt, NULL);
            else
                ret = rb->read_jpeg_file(art_img, &bm, ART_SCRATCH, fmt, NULL);
        }
    }
    if (!dst || ret <= 0 || bm.width <= 0 || bm.height <= 0)
        return false;
    int w = MIN(bm.width, s), h = MIN(bm.height, s);
    int ox = (s - w) / 2, oy = (s - h) / 2;
    const fb_data *src = (const fb_data *)(void *)art_scratch;
    for (int i = 0; i < s * s; i++)
        dst[i] = C_SURFACE;
    for (int y = 0; y < h; y++)
        rb->memcpy(dst + (oy + y) * s + ox, src + y * bm.width, w * sizeof(fb_data));
    return true;
}

/* box filter, ART_S -> THUMB_S */
static void art_thumb(const fb_data *src, fb_data *dst)
{
    for (int ty = 0; ty < THUMB_S; ty++)
    {
        int y0 = ty * ART_S / THUMB_S, y1 = (ty + 1) * ART_S / THUMB_S;
        for (int tx = 0; tx < THUMB_S; tx++)
        {
            int x0 = tx * ART_S / THUMB_S, x1 = (tx + 1) * ART_S / THUMB_S;
            unsigned r = 0, g = 0, b = 0, n = (y1 - y0) * (x1 - x0);
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++)
                {
                    unsigned c = src[y * ART_S + x];
                    r += c >> 11;
                    g += (c >> 5) & 63;
                    b += c & 31;
                }
            dst[ty * THUMB_S + tx] = (fb_data)((r / n) << 11 | (g / n) << 5 | (b / n));
        }
    }
}

static int slot_of(const struct artslot *s, int n, uint32_t key)
{
    for (int i = 0; i < n; i++)
        if (s[i].key == key)
            return i;
    return -1;
}

/* the least recently drawn slot, never one drawn in the last frame nor one
   a pending want asks for */
static int slot_victim(struct artslot *s, int n, const struct artwant *keep, int nkeep)
{
    int best = -1;
    for (int i = 0; i < n; i++)
    {
        if (s[i].key && s[i].used + 1 >= art_frame)
            continue;
        bool kept = false;
        for (int j = 0; j < nkeep && !kept; j++)
            kept = s[i].key && keep[j].key == s[i].key;
        if (kept)
            continue;
        if (!s[i].key)
            return i;
        if (best < 0 || s[i].used < s[best].used)
            best = i;
    }
    return best;
}

static bool art_on_screen(uint32_t key)
{
    for (int j = 0; j < n_want_big; j++)
        if (want_big[j].key == key)
            return true;
    for (int j = 0; j < n_want_th; j++)
        if (want_th[j].key == key)
            return true;
    return hero_wanted && want_hero.key == key;
}

/* a fresh cover is not yet "drawn": the LRU may let it go before what
   the screen shows, and the wants keep the ones the screen asks for. Only
   one the screen waits for fades in: a prefetched one changes nothing. */
static void art_publish(struct artslot *s, uint32_t key)
{
    s->key = key;
    s->t = NOW_US();
    s->used = art_frame - 2;
    if (art_on_screen(key))
        art_arrival = s->t;
}

/* art_tmp and thumb_tmp into the cache's slot */
static bool art_store(int slot)
{
    int bb = ART_PX * sizeof(fb_data), tb = THUMB_PX * sizeof(fb_data);
    return rb->lseek(art_fd_big, (off_t)slot * bb, SEEK_SET) >= 0
           && rb->write(art_fd_big, art_tmp, bb) == bb
           && rb->lseek(art_fd_th, (off_t)slot * tb, SEEK_SET) >= 0
           && rb->write(art_fd_th, thumb_tmp, tb) == tb;
}

/* one cover into RAM: read back from the disk cache, or decoded (and then
   added to the cache). Nothing here yields between choosing a slot and
   filling it but the disk read, and the slot is marked empty during it.
   False when there was nothing to do: no slot could be freed. */
static bool art_load(uint32_t key, int32_t seek, const char *path, int how, bool big)
{
    int i = idx_find(key);
    if (i >= 0)
    {
        struct artslot *s = big ? bigs : thumbs;
        int n = big ? BIG_SLOTS : THUMB_SLOTS;
        int v = big ? slot_victim(s, n, want_big, n_want_big)
                    : slot_victim(s, n, want_th, n_want_th);
        if (v < 0)
            return false;
        int px = big ? ART_PX : THUMB_PX;
        fb_data *dst = (big ? big_px : thumb_px) + v * px;
        int fd = big ? art_fd_big : art_fd_th;
        s[v].key = 0;
        unsigned long t0 = NOW_US();
        int bytes = px * sizeof(fb_data);
        bool ok = fd >= 0 && rb->lseek(fd, (off_t)IDX_SLOT(aidx[i].v) * bytes, SEEK_SET) >= 0
                  && rb->read(fd, dst, bytes) == bytes;
        unsigned long dt = NOW_US() - t0;
        ast.rd++;
        ast.rd_sum += dt;
        ast.rd_max = MAX(ast.rd_max, dt);
        if (ok)
            art_publish(&s[v], key);
        else
            aidx[i].v = IDX_CHECKED;    /* unreadable: no cover for this session */
        return true;
    }

    if (path)
        rb->strlcpy(art_path, path, sizeof(art_path));
    unsigned long t0 = NOW_US();
    static bool dec_up;
    boost(&dec_up, true);       /* a cover comes in four times sooner */
    art_decoding = true;
    bool ok = (path || art_track(seek)) && art_decode(ART_S, art_tmp, how);
    art_decoding = false;
    boost(&dec_up, false);
    unsigned long dt = NOW_US() - t0;
    if (!ok)
    {
        ast.none++;
        idx_put(key, IDX_CHECKED, 0, false);    /* looked for again next session */
        return true;
    }
    ast.dec++;
    ast.dec_sum += dt;
    ast.dec_max = MAX(ast.dec_max, dt);

    art_thumb(art_tmp, thumb_tmp);
    int v = slot_victim(thumbs, THUMB_SLOTS, want_th, n_want_th);
    if (v >= 0)
    {
        rb->memcpy(thumb_px + v * THUMB_PX, thumb_tmp, THUMB_PX * sizeof(fb_data));
        art_publish(&thumbs[v], key);
    }
    bool wanted = big;
    for (int j = 0; j < n_want_big; j++)
        wanted |= want_big[j].key == key;
    v = wanted ? slot_victim(bigs, BIG_SLOTS, want_big, n_want_big) : -1;
    if (v >= 0)
    {
        rb->memcpy(big_px + v * ART_PX, art_tmp, ART_PX * sizeof(fb_data));
        art_publish(&bigs[v], key);
    }

    /* into the cache: the data first, the index entry that points at it
       last, so an interrupted write leaves no entry behind */
    if (art_fd_idx < 0 || aidx_n >= IDX_MAX || !art_store(art_slots))
        return true;
    idx_put(key, (uint32_t)art_slots++ << 1 | 1 | IDX_CHECKED, art_sig, true);
    return true;
}

/* the decoder gives the CPU back only once a row of blocks is done, tens
   of ms into a large JPEG: while the screen moves, covers are only read
   back from the cache, and decoding waits until it has been still a while */
#define T_ART_HOLD  200     /* ms */
static unsigned long ui_move_us;
static bool art_deferred;

/* home's cover at full size: from its file when it holds this key, else,
   with decode, decoded and written there. False when there was nothing to
   do: not in the file and no decode, or the screen moves and decoding waits */
/* sig: the source, as the cache's index has it; another there, the
   cover is decoded again */
struct herohdr { uint32_t magic, key, size, sig; };
static uint32_t hero_miss;              /* a key the file was found not to hold */
static bool hero_load(const struct artwant *w, bool decode)
{
    struct herohdr h;
    int bytes = HERO_PX * sizeof(fb_data);
    if (hero_miss != w->key)
    {
        hero.key = 0;
        int i = idx_find(w->key);
        int fd = rb->open(ART_HERO, O_RDONLY);
        bool ok = fd >= 0 && rb->read(fd, &h, sizeof(h)) == sizeof(h)
                  && h.magic == ART_MAGIC && h.key == w->key && h.size == HERO_S
                  && (i < 0 || aidx[i].sig == h.sig)
                  && rb->read(fd, hero_px, bytes) == bytes;
        if (fd >= 0)
            rb->close(fd);
        if (ok)
        {
            art_publish(&hero, w->key);
            return true;
        }
        hero_miss = w->key;
    }
    if (!decode)
        return false;
    if (NOW_US() - ui_move_us < T_ART_HOLD * 1000ul)
    {
        art_deferred = true;
        return false;
    }
    hero.key = 0;
    if (w->path)
        rb->strlcpy(art_path, w->path, sizeof(art_path));
    static bool dec_up;
    boost(&dec_up, true);
    art_decoding = true;
    bool ok = (w->path || art_track(w->seek)) && art_decode(HERO_S, hero_px, w->how);
    art_decoding = false;
    boost(&dec_up, false);
    if (!ok)
    {
        hero_none = w->key;
        return true;
    }
    h = (struct herohdr){ ART_MAGIC, w->key, HERO_S, art_sig };
    int fd = rb->open(ART_HERO, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0)
    {
        if (rb->write(fd, &h, sizeof(h)) != sizeof(h)
            || rb->write(fd, hero_px, bytes) != bytes)
            h.key = 0;
        rb->close(fd);
        if (!h.key)
            rb->remove(ART_HERO);
    }
    hero_miss = h.key ? 0 : w->key;
    art_publish(&hero, w->key);
    return true;
}

static bool art_missing(const struct artslot *s, int n, uint32_t key)
{
    return key && slot_of(s, n, key) < 0 && !art_known_none(key);
}

/* key's cover gone from RAM, wherever it was */
static void art_forget(uint32_t key)
{
    for (int i = 0; i < THUMB_SLOTS; i++)
        if (thumbs[i].key == key)
            thumbs[i].key = 0;
    for (int i = 0; i < BIG_SLOTS; i++)
        if (bigs[i].key == key)
            bigs[i].key = 0;
    if (hero.key == key)
        hero.key = 0;
    if (hero_none == key)
        hero_none = 0;
    if (hero_miss == key)
        hero_miss = 0;
    if (scaled_key == key)
        scaled_key = 0;
}

/* a cover read back from the cache, once a session: where it comes from
   looked up again, not decoded. Another file or another size: decoded
   anew into its slot; none any more: the key has none. While the screen
   moves, this waits. False when there was nothing to do. */
static bool art_check(const struct artwant *w)
{
    int i = idx_find(w->key);
    if (i < 0 || !(aidx[i].v & 1) || (aidx[i].v & IDX_CHECKED))
        return false;
    if (NOW_US() - ui_move_us < T_ART_HOLD * 1000ul)
    {
        art_deferred = true;
        return false;
    }
    aidx[i].v |= IDX_CHECKED;
    uint32_t v = aidx[i].v, was = aidx[i].sig;
    if (w->path)
        rb->strlcpy(art_path, w->path, sizeof(art_path));
    else if (!art_track(w->seek))
        return true;        /* the album is gone from the database */
    static char from[MAX_PATH];
    rb->strlcpy(from, art_path, sizeof(from));
    static bool dec_up;
    boost(&dec_up, true);
    art_decoding = true;
    bool ok = art_decode(0, NULL, w->how);
    if (ok && art_sig == was)
    {
        art_decoding = false;
        boost(&dec_up, false);
        return true;
    }
    rb->strlcpy(art_path, from, sizeof(art_path));
    ok = ok && art_decode(ART_S, art_tmp, w->how);
    art_decoding = false;
    boost(&dec_up, false);
    art_forget(w->key);
    if (ok)
    {
        art_thumb(art_tmp, thumb_tmp);
        ok = art_fd_idx >= 0 && art_store(IDX_SLOT(v));
    }
    if (ok)
        idx_put(w->key, v, art_sig, true);
    else
    {
        idx_put(w->key, IDX_CHECKED, 0, art_fd_idx >= 0);  /* none: dropped from the file */
        art_arrival = NOW_US();     /* nothing comes in: the screen redraws for it */
    }
    return true;
}

static bool art_can(uint32_t key)
{
    if (idx_find(key) >= 0 || NOW_US() - ui_move_us >= T_ART_HOLD * 1000ul)
        return true;
    art_deferred = true;
    return false;
}

/* the next piece of work, most urgent first: the covers on screen, the
   thumbnails on screen, then the album list around its selection, unless
   Now Playing hides it */
static bool art_job(void)
{
    art_deferred = false;
    /* home's full-size cover: straight from its file when it is there,
       decoded only once the cache's cover is up */
    bool hw = hero_wanted && want_hero.key != hero.key && want_hero.key != hero_none
              && !art_known_none(want_hero.key);
    if (hw && hero_load(&want_hero, false))
        return true;
    for (int i = 0; i < n_want_big; i++)
    {
        struct artwant w = want_big[i];
        if (art_missing(bigs, BIG_SLOTS, w.key) && art_can(w.key)
            && art_load(w.key, w.seek, w.path, w.how, true))
            return true;
    }
    if (hw && hero_load(&want_hero, true))
        return true;
    for (int i = 0; i < n_want_th; i++)
    {
        struct artwant w = want_th[i];
        if (art_missing(thumbs, THUMB_SLOTS, w.key) && art_can(w.key)
            && art_load(w.key, w.seek, w.path, w.how, false))
            return true;
    }
    /* the covers on screen that came from the cache: still what their
       files hold? */
    for (int i = 0; i < n_want_big; i++)
        if (art_check(&want_big[i]))
            return true;
    for (int i = 0; i < n_want_th; i++)
        if (art_check(&want_th[i]))
            return true;
    if (hero_wanted && art_check(&want_hero))
        return true;
    struct column *c = &cols[depth];
    if (cols_busy || np_open || c->kind != K_ALBUMS)
        return false;
    for (int d = 1; d <= PREFETCH; d++)
        for (int sg = 1; sg >= -1; sg -= 2)
        {
            int k = c->sel + sg * d;
            if (k < 0 || k >= c->count)
                continue;
            uint32_t key = c->items[k].key;
            int32_t seek = c->items[k].seek;
            if (art_missing(thumbs, THUMB_SLOTS, key) && art_can(key)
                && art_load(key, seek, NULL, AH_SETTING, false))
                return true;
        }
    return false;
}

static void art_thread(void)
{
    struct queue_event ev;
    while (!art_quit)
    {
        if (art_job())
        {
            rb->yield();
            continue;
        }
        art_idle = true;
        art_poked = false;
        rb->queue_wait_w_tmo(&art_q, &ev, art_deferred ? HZ / 10 : HZ / 4);
        art_idle = false;
    }
}

static void art_poke(void)
{
    if (art_idle && !art_poked && !art_quit)
    {
        art_poked = true;
        rb->queue_post(&art_q, 1, 0);
    }
}

/* a frame starts: what it draws is what the loader works on next */
static void art_frame_begin(void)
{
    art_frame++;
    n_want_big = n_want_th = 0;
    hero_wanted = false;
}

static int art_fade(const struct artslot *s)
{
    unsigned long dt = now_us - s->t;
    return dt >= T_ART_FADE * 1000ul ? 256 : ease((int)(dt * 256 / (T_ART_FADE * 1000ul)));
}

static bool art_fading(void)
{
    return now_us - art_arrival < (T_ART_FADE + 40) * 1000ul;
}

/* a cover's pixels, NULL while it loads or when there is none: *none
   tells which. path: a track to look in instead of the album's tracks */
static const fb_data *art_get(uint32_t key, int32_t seek, const char *path, int how,
                              bool big, int *fade, bool *none)
{
    *none = !key;
    if (!key)
        return NULL;
    struct artslot *s = big ? bigs : thumbs;
    int i = slot_of(s, big ? BIG_SLOTS : THUMB_SLOTS, key);
    if (i >= 0)
    {
        s[i].used = art_frame;
        *fade = art_fade(&s[i]);
        /* from the cache and not yet checked this session: wanted, for
           the loader to look at its source */
        int x = idx_find(key);
        if (x >= 0 && (aidx[x].v & 1) && !(aidx[x].v & IDX_CHECKED))
        {
            if (big && n_want_big < (int)ARRAYLEN(want_big))
                want_big[n_want_big++] = (struct artwant){ key, seek, path, how };
            else if (!big && n_want_th < WANT_THUMBS)
                want_th[n_want_th++] = (struct artwant){ key, seek, path, how };
            art_poke();
        }
        return (big ? big_px + i * ART_PX : thumb_px + i * THUMB_PX);
    }
    if (art_known_none(key))
    {
        *none = true;
        return NULL;
    }
    if (big && n_want_big < (int)ARRAYLEN(want_big))
        want_big[n_want_big++] = (struct artwant){ key, seek, path, how };
    else if (!big && n_want_th < WANT_THUMBS)
        want_th[n_want_th++] = (struct artwant){ key, seek, path, how };
    art_poke();
    return NULL;
}

/* a cover and its key; with ukey, an episode's: without a cover of its
   own it shows its show's (ukey), which also stays under its own while
   that fades in */
struct cover { const fb_data *px, *under; uint32_t key, ukey; int fade, ufade; bool none; };
static void cover_get(uint32_t key, uint32_t ukey, int32_t seek, const char *path, int how,
                      bool big, struct cover *c)
{
    c->under = NULL;
    c->key = key;
    c->ukey = ukey;
    c->fade = c->ufade = 256;
    c->px = art_get(key, seek, path, how, big, &c->fade, &c->none);
    if (!ukey || (c->px && c->fade == 256))
        return;
    bool sn;
    c->under = art_get(ukey, seek, path, AH_SHOW, big, &c->ufade, &sn);
    if (c->px)
        return;
    c->px = c->under;
    c->key = ukey;
    c->fade = c->ufade;
    c->none = sn;
    c->under = NULL;
}

/* home's cover at full size, NULL until it is in */
static const fb_data *hero_get(uint32_t key, int32_t seek, const char *path, int how,
                               int *fade)
{
    if (!key)
        return NULL;
    if (hero.key == key)
    {
        *fade = art_fade(&hero);
        return hero_px;
    }
    want_hero = (struct artwant){ key, seek, path, how };
    hero_wanted = true;
    art_poke();
    return NULL;
}

/* the loader's memory, taken from the start of the interface's */
static void art_carve(char **buf, size_t *size)
{
    char *p = *buf;
    aidx = (struct idxent *)(void *)p;      p += IDX_MAX * sizeof(struct idxent);
    thumb_px = (fb_data *)(void *)p;        p += THUMB_SLOTS * THUMB_PX * sizeof(fb_data);
    big_px = (fb_data *)(void *)p;          p += BIG_SLOTS * ART_PX * sizeof(fb_data);
    art_tmp = (fb_data *)(void *)p;         p += ART_PX * sizeof(fb_data);
    thumb_tmp = (fb_data *)(void *)p;       p += THUMB_PX * sizeof(fb_data);
    scaled_px = (fb_data *)(void *)p;       p += ART_PX * sizeof(fb_data);
    hero_px = (fb_data *)(void *)p;         p += HERO_PX * sizeof(fb_data);
    p = (char *)(((uintptr_t)p + 15) & ~(uintptr_t)15);
    art_scratch = p;                        p += ART_SCRATCH;
    *size -= p - *buf;
    *buf = p;
    art_quit = true;
}

/* the cache opens and the loader starts: on the way in */
static void art_start(void)
{
    if (!art_quit)
        return;
    art_quit = art_poked = false;
    art_open();
    rb->queue_init(&art_q, false);
    art_tid = rb->create_thread(art_thread, art_stack, sizeof(art_stack), 0,
                                "covers" IF_PRIO(, PRIORITY_BACKGROUND)
                                IF_COP(, CPU));
    art_idle = !art_tid;    /* no thread: nothing will come, nothing to wait for */
}

/* the loader stops and the cache closes: on the way out, and before the
   disk goes over to USB */
static void art_exit(void)
{
    if (art_quit)
        return;
    art_quit = true;
    if (art_tid)
    {
        rb->queue_post(&art_q, 1, 0);
        rb->thread_wait(art_tid);
    }
    rb->queue_delete(&art_q);
    art_close();
}

static void art_log(int fd)
{
    rb->fdprintf(fd, "\ncovers: %d decoded (max %lu.%lu ms, total %lu.%lu ms), %d without art, "
                     "%d read from the cache (max %lu.%lu ms, avg %lu.%lu ms), %d in the index\n",
                 ast.dec, MS(ast.dec_max), MS(ast.dec_sum), ast.none,
                 ast.rd, MS(ast.rd_max), MS(ast.rd ? ast.rd_sum / ast.rd : 0), aidx_n);
}

/* ---------- blits ---------- */
/* straight into the framebuffer, clipped to the current viewport */
static inline void put_px(fb_data *d, uint32_t sp, unsigned a)     /* a 0..32 */
{
    if (a < 32)
    {
        uint32_t o = spread(*d);
        sp = ((o * (32 - a) + sp * a) >> 5) & M_GRB;
    }
    *d = (fb_data)(sp | (sp >> 16));
}

static void blit(const fb_data *src, int sstride, int x, int y, int w, int h, int alpha)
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
            rb->memcpy(d, s, w * sizeof(fb_data));
        else
            for (int i = 0; i < w; i++)
                put_px(d + i, spread(s[i]), a);
    }
}

/* fill() at an opacity, 0..256 */
static void fill_a(int x, int y, int w, int h, unsigned c, int alpha)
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

/* how much of pixel [p, p + 256) the span [a, b) covers, 1/256 units */
static int cover_of(int p, int a, int b)
{
    return clampi(MIN(p + 256, b) - MAX(p, a), 0, 256);
}

/* the square scaled into the rectangle (1/256 px) over the pixels
   [x0, x1) x [y0, y1) of dst, whose origin is the screen's: centred and
   cropped to fill, sampled bilinearly at 1/32 px, the edge pixels weighted
   by how much of them the rectangle covers */
static void scale_cover(const fb_data *src, int s, fb_data *dst, int dstride,
                        int x0, int x1, int y0, int y1,
                        int x8, int y8, int w8, int h8, int32_t k, int alpha)
{
    int xc = x8 + w8 / 2, yc = y8 + h8 / 2;
    const int32_t lim = (s - 1) << 16;
    int32_t u0 = (s << 15) - 32768 + (int32_t)(((int64_t)(x0 * 256 + 128 - xc) * k) >> 8);
    int32_t v = (s << 15) - 32768 + (int32_t)(((int64_t)(y0 * 256 + 128 - yc) * k) >> 8);
    for (int y = y0; y < y1; y++, v += k)
    {
        int32_t vc = clampi(v, 0, lim);
        int sy0 = vc >> 16, fy = (vc >> 11) & 31, sy1 = MIN(sy0 + 1, s - 1);
        const fb_data *r0 = src + sy0 * s, *r1 = src + sy1 * s;
        int ay = alpha * cover_of(y * 256, y8, y8 + h8) / 256;
        fb_data *d = dst + y * dstride;
        int32_t u = u0;
        for (int x = x0; x < x1; x++, u += k)
        {
            int32_t uc = clampi(u, 0, lim);
            int sx0 = uc >> 16, fx = (uc >> 11) & 31, sx1 = MIN(sx0 + 1, s - 1);
            uint32_t t = ((spread(r0[sx0]) * (32 - fx) + spread(r0[sx1]) * fx) >> 5) & M_GRB;
            uint32_t b = ((spread(r1[sx0]) * (32 - fx) + spread(r1[sx1]) * fx) >> 5) & M_GRB;
            uint32_t c = ((t * (32 - fy) + b * fy) >> 5) & M_GRB;
            int a = ay;
            if (x == x0 || x == x1 - 1)
                a = a * cover_of(x * 256, x8, x8 + w8) / 256;
            put_px(d + x, c, a * 32 / 256);
        }
    }
}

/* so a cover at rest is scaled once */
static int scaled_w, scaled_h;

/* a cover drawn into a rectangle given in 1/256 px. On whole pixels at the
   square's own scale it is a plain copy; on whole pixels at another scale
   (Now Playing at rest) it is scaled once and then copied; only a cover on
   the move is scaled every frame. */
static void blit_cover(const fb_data *src, int s, uint32_t key, int x8, int y8, int w8, int h8,
                       int alpha)
{
    if (w8 <= 0 || h8 <= 0 || alpha <= 0)
        return;
    unsigned long t0 = NOW_US();
    int32_t k = (int32_t)(((int64_t)s << 24) / MAX(w8, h8));   /* src px per px, 16.16 */
    bool whole = !((x8 | y8 | w8 | h8) & 255);
    int w = w8 >> 8, h = h8 >> 8;
    if (whole && k == 65536)
        blit(src + (s - h) / 2 * s + (s - w) / 2, s,
             x8 >> 8, y8 >> 8, w, h, alpha);
    else if (whole && s == ART_S && w <= ART_S && h <= ART_S)
    {
        if (scaled_key != key || scaled_w != w || scaled_h != h)
        {
            scale_cover(src, s, scaled_px, w, 0, w, 0, h, 0, 0, w8, h8, k, 256);
            scaled_key = key;
            scaled_w = w;
            scaled_h = h;
        }
        blit(scaled_px, w, x8 >> 8, y8 >> 8, w, h, alpha);
    }
    else
    {
        int x0 = MAX(x8 >> 8, bl_x0), x1 = MIN((x8 + w8 + 255) >> 8, bl_x1);
        int y0 = MAX(y8 >> 8, bl_y0), y1 = MIN((y8 + h8 + 255) >> 8, bl_y1);
        if (x0 < x1 && y0 < y1)
            scale_cover(src, s, fb, fb_stride, x0, x1, y0, y1, x8, y8, w8, h8, k, alpha);
    }
    us_art += NOW_US() - t0;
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

static void text_mask(const char *s, int f)
{
    if (f == tmask_f && !rb->strcmp(s, tmask_s))
        return;
    struct font *pf = rb->font_get(fonts[f]);
    int h = MIN(pf->height, MASK_H), x = 0;
    rb->memset(tmask, 0, sizeof(tmask));
    for (const unsigned char *p = (const unsigned char *)s; *p; )
    {
        ucschar_t ch;
        p = rb->utf8decode(p, &ch);
        int w = rb->font_get_width(pf, ch);
        if (x + w > MASK_W)
            break;
        const unsigned char *bits = rb->font_get_bits(pf, ch);
        unsigned char *d = tmask + MASK_S + 1 + x;
        for (int r = 0; r < h; r++, d += MASK_S)
            for (int c = 0; c < w; c++)
            {
                /* 4 bits a pixel, rows run on, low nibble first; the value
                   is how much of the background shows through */
                if (pf->depth)
                {
                    int i = r * w + c;
                    d[c] = (15 - ((bits[i >> 1] >> ((i & 1) << 2)) & 15)) * 17;
                }
                else            /* 1 bit: a byte holds 8 rows of a column */
                    d[c] = (bits[(r >> 3) * w + c] >> (r & 7) & 1) ? 255 : 0;
            }
        x += w;
    }
    tmask_w = x;
    tmask_h = h;
    tmask_f = f;
    rb->strlcpy(tmask_s, s, sizeof(tmask_s));
}

/* s in font f, its top left at (x8, y8) in 1/256 px, kx / 256 and ky / 256
   screen pixels per font pixel across and down, in ink c, alpha 0..256 */
static void text_scaled(const char *s, int f, int x8, int y8, int kx, int ky,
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

/* s on its way from font fa (q 0) to font fb (q 256): both drawn in the
   same box, its width and height those of either end blended, so the two
   words lie on each other; xf 0..256 is how much of fb shows */
static void text_morph(const char *s, int fa, int fb, int x8, int y8, int q, int xf,
                       unsigned c, int alpha)
{
    int wa = MAX(1, text_w(s, fa)), wb = MAX(1, text_w(s, fb));
    int ha = font_h[fa], hb = font_h[fb];
    int w8 = wa * 256 + (wb - wa) * q, h8 = ha * 256 + (hb - ha) * q;
    text_scaled(s, fa, x8, y8, w8 / wa, h8 / ha, c, alpha * (256 - xf) / 256);
    text_scaled(s, fb, x8, y8, w8 / wb, h8 / hb, c, alpha * xf / 256);
}

/* ---------- home layout ---------- */
/* the menu on the left half, the selected entry in a taller row; the
   panel on the right half shows what the entry holds */
#define HOME_LX     16      /* labels' block, left edge */
#define HROW_SEL_H  ROW_H   /* the selected entry keeps its row: only its type changes */
#define HPANEL_X    160
#define HP_SLIDE    24      /* a panel's content travels this far as it changes */
#define HART_X      (HPANEL_X + 10)
#define HART_Y      50

static int home_top(void)
{
    int total = ROW_H * (hcol.count - 1) + HROW_SEL_H;
    return SB_H + (LCD_HEIGHT - SB_H - total) / 2;
}

/* the bell: how far in a label sits, by its distance from the selection
   (1/256 rows); returns 1/256 px */
static int home_indent(int d)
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
static void home_label_at(int k, int *x, int *y)
{
    *x = HOME_LX + home_indent(0) / 256;
    *y = home_top() + k * ROW_H + (HROW_SEL_H - font_h[F_HOME]) / 2;
}

/* ---------- what each level shows ---------- */
/* from level 2 on, one full-width list: an artist's albums, an album's or a
   genre's tracks; a settings panel, a show's episodes and an empty page
   take the screen from level 1 */
static bool wide_at(int d)
{
    if (cols[d].kind == K_MENU)
        return false;
    return d >= 2 || (d == 1 && (cols[1].kind == K_PANEL || cols[1].kind == K_EPISODES
                                 || cols[1].kind == K_PLTRACKS || cols[1].kind == K_SOON
                                 || cols[1].kind == K_CHAPTERS));
}
/* the title stays on: always beside columns; over a settings panel too,
   where the category follows "Settings" */
static bool titled(int d)
{
    if (cols[d].kind == K_MENU)
        return false;       /* the row it is for heads it */
    return !wide_at(d) || (d == 1 && section == H_SETTINGS);
}
static bool sets_morph;     /* this frame a category's label is the title's */
/* this frame the stack's covers fly, bit k the one of row k */
static int stack_pair;
/* the cover shows with an artist's albums, with an album's tracks, with
   a show's episodes and with a book's chapters */
static bool art_at(int d)
{
    return (d >= 2 && (cols[d].kind == K_ALBUMS
                       || (cols[d].kind == K_TRACKS && cols[d].filt_tag[0] == tag_album)))
           || (d >= 1 && ((cols[d].kind == K_EPISODES && cols[d].show)
                          || cols[d].kind == K_CHAPTERS));
}

/* ---------- header blocks ---------- */
/* under the title on levels 0-1; deeper the title is gone and the name
   heads the screen in the headline font */
static int hdr_y(int d) { return titled(d) ? HDR_Y : HDR_Y2; }
static int hdr_w(int d)
{
    if (d == 0)
        return LCD_WIDTH - 2 * HOME_X;
    if (art_at(d))
        return ART2_X - HOME_X - 8;
    return wide_at(d) || cols[d].kind == K_MENU ? LCD_WIDTH - 2 * HOME_X
                                                : ACTIVE_X - HOME_X - 12;
}
static int lead(int f) { return font_h[f] - LEAD_CUT; }    /* line step inside a block */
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

/* word wrap on 2 lines, the second one cut with "..."; rest, when given,
   where in s the cut line starts, -1 when nothing is cut */
static void wrap2(const char *s, int f, int w, char l[2][64], int *lines, int *rest)
{
    char tmp[64];
    int dummy;
    if (!rest)
        rest = &dummy;
    *rest = -1;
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
        *rest = 0;
        return;
    }
    tmp[cut] = '\0';
    rb->strlcpy(l[0], tmp, 64);
    const char *r = tmp + cut + 1;
    int n = fit_len(r, f, w);
    rb->strlcpy(l[1], fitted(r, n), 64);
    if (n >= 0)
        *rest = cut + 1;
    *lines = 2;
}

static void set_header(int d, const char *ctx, const char *sub, const char *count)
{
    struct header *h = &hdrs[d];
    h->font = titled(d) ? F_LIST : F_HEAD;
    wrap2(ctx, h->font, hdr_w(d), h->ctx, &h->lines, NULL);
    rb->strlcpy(h->sub, fitted(sub, fit_len(sub, F_SUB, hdr_w(d))), sizeof(h->sub));
    rb->strlcpy(h->count, count, sizeof(h->count));
    h->busy = false;
}

/* ---------- layout per level ---------- */
/* fol: 256 = the list rests at its top and only scrolls once the
   selection passes the focus line */
struct slotpos { int x, w, top, focus, anchor, fol, pas; };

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
    return MAX(hdr_bottom(d) + 8, art_at(d) ? ART2_Y + ART2_H + 4 : 0);
}

static struct slotpos slot(int i, int d)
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
    }
    if (d == 0)
    {
        s.x = i == 0 ? HOME_X : LCD_WIDTH + 8;
        if (i == 0)
            s.top = hdr_bottom(0) + 4;
        if (i == 0 && (cols[0].kind == K_SHOWS || cols[0].kind == K_PLAYLISTS
                       || cols[0].kind == K_BOOKS))
        {
            /* the shows, the playlists, the books: wide, scrolling once
               the selection is down */
            s.x = HOME_X - TEXT_INSET;
            s.w = LCD_WIDTH - 2 * s.x;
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
            s.x = HOME_X - TEXT_INSET;
            s.w = LCD_WIDTH - 2 * (HOME_X - TEXT_INSET);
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
        s.x = ACTIVE_X;
        if (cols[d].kind == K_MENU)
            s.top = ptop;   /* its rows pass under the header, not over it */
    }
    else if (i < d)
        s.x = PASSIVE_X - COL_STEP * (d - 1 - i);
    else
        s.x = LCD_WIDTH + 8;
    return s;
}

static void art_rect(int d, int *x, int *y, int *w, int *h)
{
    *x = art_at(d) ? ART2_X : LCD_WIDTH;
    *y = ART2_Y;
    *w = LCD_WIDTH - ART2_X;
    *h = ART2_H;
}

/* the episodes whose covers the last scenes showed (seek -4): the one
   selected and the one before, which a transition may still draw */
struct epart { uint32_t key; char path[MAX_PATH]; };
static struct epart ep_arts[2];
static int ep_art_last;

static const struct epart *ep_art_of(uint32_t key)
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
static void art_of_level(int d, uint32_t *key, int32_t *seek, uint32_t *ukey)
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
            rb->strlcpy(a->path, f, sizeof(a->path));
        }
    }
    else if (c->count > 0 && c->kind == K_ALBUMS)
    {
        *key = c->items[c->sel].key;
        *seek = c->items[c->sel].seek;
    }
}

static struct mp3entry *playing_id3(void);

static int sb_width(int d) { return art_at(d) ? ART2_X : LCD_WIDTH; }
static int title_x(int d) { return d == 0 ? HOME_X : titled(d) ? HOME_X - TITLE_STEP : -240; }

/* ---------- scene graph ---------- */
/* A screen is a list of nodes with stable ids, emitted in drawing order.
   A transition pairs the nodes of the scene it leaves with those of the
   scene it enters and interpolates each pair; a node on one side only
   enters (or leaves) through a preset: an offset, a fade, a stagger. */
/* ND_BART is the browser's cover while the sheet is on its way out: it has
   to stay under the sheet. ND_ART is the one that flies, over the sheet
   and over Now Playing's parts, which come and go with the sheet. */
/* home's menu and panel come first; the title comes after the lists: a
   section's title grows out of home's menu across the rows coming in, and
   a list softens its cut edge by fading what is under it */
/* ND_STACK is a playlist's two covers, flying between their stack on the
   playlist's row and the rows of its first two tracks */
/* ND_VIEW is a screen of its own in place of the browser: Time & Date,
   Storage, Equalizer, Track Info */
enum { V_NONE, V_CLOCK, V_STORAGE, V_EQ, V_INFO, V_KB };
static int view;
enum nkind { ND_HOME, ND_HPANEL, ND_HDR, ND_LIST, ND_TITLE, ND_STACK, ND_BART, ND_VIEW,
             ND_SHEET, ND_NPMETA, ND_NPPROG, ND_NPCHIPS, ND_ART, ND_QUEUE, ND_QS, ND_SB,
             ND_KINDS };
static const char *kind_name(int k)
{
    static const char *const names[ND_KINDS] = {
        "home", "home-panel", "header", "list", "title", "stack", "cover-under", "view",
        "sheet",
        "np-meta", "np-progress", "np-chips", "cover", "queue", "quick", "statusbar",
    };
    return k >= 0 && k < ND_KINDS ? names[k] : "-";
}
#define NID(k, i)   ((k) << 4 | (i))
#define NKIND(id)   ((id) >> 4)

struct node {
    unsigned char id;
    bool rel;                           /* y measured from the NP sheet */
    union {
        /* x y: the top left; home: the selected label on home */
        struct { int d, x, y; bool home; } title;
        struct { int d, x, y; } hdr;
        struct { int col, act; struct slotpos s; } list;
        /* cover, queue; seek -1: the playing track's, -2: the resume
           track's; ukey: an episode's show, whose cover stands in for its
           own; dim 0..256 takes from its alpha */
        struct { int x, y, w, h; uint32_t key, ukey; int32_t seek; int dim; bool panel; } rect;
        struct { int relx, rely, view; } band;  /* NP parts, quick screen, a view */
        /* a playlist's cover; lines: its edge and shade, 0..256 */
        struct { int x, y, lines; uint32_t key; const char *file; } stack;
        struct { int py; } sheet;
        struct { int w; } sb;
    };
};
#define SCENE_MAX   16
static struct node sc_a[SCENE_MAX], sc_b[SCENE_MAX];
static int n_a, n_b;
static int cur_py;                      /* the sheet's top edge, this frame */

enum tk { TK_NONE, TK_IN, TK_OUT, TK_NP_OPEN, TK_NP_CLOSE, TK_PLAY,
          TK_QUEUE_OPEN, TK_QUEUE_CLOSE, TK_QS_OPEN, TK_QS_CLOSE,
          TK_UNPLAY, TK_HOME_OPEN, TK_HOME_BACK, TK_VIEW_OPEN, TK_VIEW_CLOSE };
static const short tk_total[] = { 0, 400, 400, 300, 230, 360, 260, 260,
                                  200, 200, 360, 400, 400, 260, 260 };
static int tkind;
static unsigned long tk_t0;
static bool tk_on;
static bool art_rides;      /* the cover leaves with the sheet, not alone */

enum fxrole { FX_PAIR, FX_IN, FX_OUT };
/* off: the missing end of a one-sided node is synthesized from its own
   rect, projected just past the right edge, instead of a preset constant */
struct fx { short delay, dur, dx, dy; unsigned char fade, stagger, off; };

static bool np_quick;
static int np_chip;
#define NCHIPS 3
static const char *const chip_label[NCHIPS] = { "Shuffle", "Repeat", "Speed" };
static const struct settings_list *chip_set[2];     /* shuffle, repeat */

/* a track waiting for the first frame of the transition to be on screen */
static int play_pending = -1;

/* the quick screen, a band over everything, in two pages: Light, Sleep
   and, while there is playback, Audio Effects; then those, two by two:
   the Equalizer, Bass Depth, Ear Fatigue Reduction and Volume Leveling */
#define QS_H        64
#define QS_FX_H     112
#define QS_CELL_H   48
static bool qs_open;
static int qs_page;
static int qs_sel;          /* the cell in focus, in reading order */
static int qs_h(void) { return qs_page ? QS_FX_H : QS_H; }
static int sleep_idx;
static const short sleep_min[] = { 0, 15, 30, 45, 60, 90, 120 };
static unsigned long vol_t0;
static bool vol_shown;

/* lookup: the wheel, or a held PREV / NEXT, moves a target position */
static bool seek_on;
static int seek_hold;       /* -1 / 1 while PREV / NEXT is held */
static unsigned long seek_wind_t0, seek_wind_at;   /* held since, last moved */
static long seek_ms;
static unsigned long seek_t0;

/* the queue, over Now Playing */
static struct column qcol;
static struct arena qarena;
static int q_first, q_amount;
static bool q_open;

static void go(int kind, const char *what)
{
    tkind = kind;
    tk_t0 = NOW_US();
    tk_on = true;
    session_end();
    session_mark(what);
}

static struct node *nd(struct node *out, int *n, int id, bool rel)
{
    struct node *p = &out[(*n)++];
    rb->memset(p, 0, sizeof(*p));
    p->id = id;
    p->rel = rel;
    return p;
}

static int slot_top(const struct slotpos *s, int above, int f, int ha, int hb);

/* where row k of the active list has its thumbnail, as the list is now */
static bool row_thumb(int k, int *x, int *y)
{
    const struct column *c = &cols[depth];
    struct slotpos s = slot(depth, depth);
    int a = clampi(c->pos >> 8, 0, c->count - 1), f = c->pos & 255;
    int ha = row_h(c, a), hb = a + 1 < c->count ? row_h(c, a + 1) : ha;
    int above = 0;
    for (int i = 0; i < a; i++)
        above += row_h(c, i);
    int top = slot_top(&s, above, f, ha, hb);
    for (int i = a; i < k; i++)
        top += row_h(c, i);
    for (int i = k; i < a; i++)
        top -= row_h(c, i);
    int h = row_h(c, k);
    *x = s.x + TEXT_INSET + SEL_INDENT * row_open(c, k) / 256;
    *y = top + (h - THUMB_S - (c->kind == K_PLAYLISTS ? STACK_DH : 0)) / 2;
    return *y > s.top - THUMB_S && *y < LCD_HEIGHT;
}

/* the selected playlist's stack, or the covers of a playlist's first two
   rows: the back one first */
static void stack_nodes(struct node *out, int *n)
{
    const struct column *c = &cols[depth];
    int x, y;
    if (c->kind == K_PLAYLISTS && c->count && c->items[c->sel].file
        && row_thumb(c->sel, &x, &y))
    {
        const struct item *it = &c->items[c->sel];
        struct node *p;
        if (it->file2)
        {
            p = nd(out, n, NID(ND_STACK, 1), false);
            p->stack.x = x + STACK_BX;
            p->stack.y = y + STACK_BY;
            p->stack.lines = 256;
            p->stack.key = it->key2;
            p->stack.file = it->file2;
        }
        p = nd(out, n, NID(ND_STACK, 0), false);
        p->stack.x = x;
        p->stack.y = y;
        p->stack.lines = 256;
        p->stack.key = it->key;
        p->stack.file = it->file;
    }
    else if (c->kind == K_PLTRACKS)
    {
        for (int k = MIN(c->count, 2) - 1; k >= 0; k--)
        {
            if (!row_thumb(k, &x, &y))
                continue;
            struct node *p = nd(out, n, NID(ND_STACK, k), false);
            p->stack.x = x;
            p->stack.y = y;
            p->stack.key = c->items[k].key;
            p->stack.file = c->items[k].file;
        }
    }
}

/* the current state, as nodes, in drawing order */
static int scene_build(struct node *out)
{
    int n = 0;
    struct node *p;
    bool playing = tk_on && (tkind == TK_PLAY || tkind == TK_UNPLAY);

    /* the keyboard is a screen over anything, Now Playing too */
    if (view == V_KB)
    {
        nd(out, &n, NID(ND_VIEW, 0), false)->band.view = view;
        nd(out, &n, NID(ND_SB, 0), false)->sb.w = LCD_WIDTH;
        return n;
    }
    /* the browser is not part of Now Playing: under the sheet it is
       covered anyway, and starting playback sends it off to the left */
    if (!np_open && home_on)
    {
        p = nd(out, &n, NID(ND_HOME, 0), false);
        p = nd(out, &n, NID(ND_HPANEL, 0), false);
        p = nd(out, &n, NID(ND_TITLE, 0), false);
        p->title.home = true;
        home_label_at(hcol.sel, &p->title.x, &p->title.y);
    }
    else if (!np_open && view)
        nd(out, &n, NID(ND_VIEW, 0), false)->band.view = view;
    else if (!np_open)
    {
        p = nd(out, &n, NID(ND_TITLE, 0), false);
        p->title.d = depth;
        p->title.x = title_x(depth);
        p->title.y = TITLE_Y;

        p = nd(out, &n, NID(ND_HDR, depth), false);
        p->hdr.d = depth;
        p->hdr.x = HOME_X;
        p->hdr.y = hdr_y(depth);

        for (int i = 0; i <= depth; i++)
        {
            p = nd(out, &n, NID(ND_LIST, i), false);
            p->list.col = i;
            p->list.act = i == depth ? 256 : 0;
            p->list.s = slot(i, depth);
        }
        stack_nodes(out, &n);
    }
    if (np_open && !playing)
    {
        p = nd(out, &n, NID(ND_SHEET, 0), false);
        p->sheet.py = SB_H;
    }
    if (np_open)
    {
        /* on the way out the cover keeps its own id and stops following the
           sheet: unpaired and still, it fades where it sits instead of
           flying to the browser's slot above a sheet that hides everything */
        p = nd(out, &n, NID(ND_ART, art_rides ? 1 : 0), !art_rides);
        p->rect.x = 16; p->rect.y = 8; p->rect.w = 112; p->rect.h = 112;
        struct mp3entry *id3 = playing_id3();
        /* resuming: the track is not loaded yet, its cover is known */
        if (id3)
            track_cover(id3, &p->rect.key, &p->rect.ukey);
        else if (resume_ok)
        {
            p->rect.key = resume_key;
            p->rect.ukey = resume_show;
        }
        p->rect.seek = id3 ? -1 : -2;
    }
    else if (home_on)
    {
        /* Now Playing's panel holds the cover, which flies into the sheet
           when it opens; it slides and fades with the menu's position */
        if (hcol.count && home_ent[0] == H_NP && hcol.pos < 256)
        {
            p = nd(out, &n, NID(art_rides ? ND_BART : ND_ART, 0), false);
            int side = HOME_ART_FILL ? LCD_HEIGHT : ART_S;
            p->rect.x = HOME_ART_FILL ? HPANEL_X + (LCD_WIDTH - HPANEL_X - side) / 2 : HART_X;
            p->rect.y = (HOME_ART_FILL ? 0 : HART_Y) - HP_SLIDE * hcol.pos / 256;
            p->rect.w = p->rect.h = side;
            p->rect.dim = hcol.pos;
            p->rect.panel = true;
            struct mp3entry *id3 = playing_id3();
            if (id3)
                track_cover(id3, &p->rect.key, &p->rect.ukey);
            else
            {
                p->rect.key = resume_key;
                p->rect.ukey = resume_show;
            }
            p->rect.seek = id3 ? -1 : -2;
        }
    }
    else if (!view && art_at(depth))
    {
        p = nd(out, &n, NID(art_rides ? ND_BART : ND_ART, 0), false);
        art_rect(depth, &p->rect.x, &p->rect.y, &p->rect.w, &p->rect.h);
        art_of_level(depth, &p->rect.key, &p->rect.seek, &p->rect.ukey);
    }
    if (np_open)
    {
        static const short rely[3] = { 8, 132, 172 };
        for (int i = 0; i < 3; i++)
        {
            p = nd(out, &n, NID(ND_NPMETA + i, 0), true);
            p->band.rely = rely[i];
        }
    }
    if (q_open)
    {
        p = nd(out, &n, NID(ND_QUEUE, 0), true);
        p->rect.x = 0;
    }
    if (qs_open)
    {
        p = nd(out, &n, NID(ND_QS, 0), false);
        p->band.rely = LCD_HEIGHT - qs_h();
    }
    p = nd(out, &n, NID(ND_SB, 0), false);
    p->sb.w = np_open || view ? LCD_WIDTH : home_on ? HPANEL_X : sb_width(depth);
    return n;
}

/* how a node that is only in one of the two scenes gets there */
static struct fx fx_for(int id, int role, int kind)
{
    struct fx f = { 0, tk_total[kind], 0, 0, 0, 0, 0 };
    int k = NKIND(id);
    /* a node that lives on one side only fades by default: anything a
       preset forgets would otherwise sit opaque and vanish at the end */
    f.fade = role != FX_PAIR;
    switch (kind)
    {
        case TK_IN:
        case TK_OUT:
            f.dur = T_LEVEL;
            if (k == ND_LIST)
            {
                if (role != FX_PAIR)
                {
                    /* a column stays put and plays its rows one by one,
                       in on the way down, out on the way back up; a slide
                       of the whole block would hide the staircase */
                    f.stagger = 30;
                }
                else if (kind == TK_OUT && (id & 15) < depth)
                {
                    f.delay = 50;           /* the left column leaves last */
                    f.dur = 210;
                }
            }
            else if (k == ND_HDR && role != FX_PAIR)
            {
                /* the header leaves sideways and its replacement comes
                   in from the other side, a little later */
                bool leaving = role == FX_OUT;
                f.fade = 1;
                f.dx = (kind == TK_IN) == leaving ? -48 : 48;
                f.delay = leaving ? 0 : 90;
                f.dur = leaving ? 130 : 170;
            }
            else if (k == ND_STACK)
            {
                /* the second cover leaves the stack, or reaches it, a
                   row's stagger after the first */
                f.dur = 320;
                f.delay = (id & 15) ? 40 : 0;
            }
            else if (k == ND_ART && role != FX_PAIR)
            {
                /* the cover rides the same lateral flow as the rows: in
                   from past the right edge, out through it, no fade pop */
                f.off = 1;
                f.fade = 0;
                f.dur = 300;
                f.delay = kind == TK_IN ? 100 : 0;
            }
            break;
        case TK_VIEW_OPEN:
        case TK_VIEW_CLOSE:
            /* a view over a list: the view slides in from the right and
               back out, the list only fades, left as it was seen */
            if (role == FX_PAIR)
                break;
            if (k == ND_VIEW)
            {
                f.dx = 48;
                f.delay = kind == TK_VIEW_OPEN ? 60 : 0;
                f.dur = kind == TK_VIEW_OPEN ? 200 : 140;
            }
            else
            {
                f.delay = kind == TK_VIEW_OPEN ? 0 : 60;
                f.dur = kind == TK_VIEW_OPEN ? 120 : 200;
            }
            break;
        case TK_NP_OPEN:
            f.dur = T_NP_STAGE;
            if (k == ND_SHEET)
                f.dy = LCD_HEIGHT - SB_H;
            else if (k == ND_ART)
            {
                if (role == FX_PAIR)
                    f.dur = T_LEVEL;        /* the cover flies to its place */
                else { f.dy = 48; f.fade = 1; }
            }
            else if (k == ND_NPMETA || k == ND_NPPROG || k == ND_NPCHIPS)
            {
                f.delay = k == ND_NPMETA ? 40 : k == ND_NPPROG ? 60 : 80;
                f.dy = 48;
                f.fade = 1;
            }
            break;
        case TK_NP_CLOSE:
            f.dur = T_NP_CLOSE;
            if (k == ND_SHEET)
                f.dy = LCD_HEIGHT - SB_H;
            else if (k == ND_QUEUE)
                f.dx = LCD_WIDTH;
            else if (k == ND_QS)
                f.dy = qs_h() + 8;
            break;
        case TK_QS_OPEN:
        case TK_QS_CLOSE:
            f.dur = T_NP_STAGE;
            if (k == ND_QS)
            {
                f.dy = qs_h() + 8;
                f.fade = 1;
            }
            break;
        case TK_QUEUE_OPEN:
        case TK_QUEUE_CLOSE:
            f.dur = T_QUEUE;
            if (k == ND_QUEUE)
                f.dx = LCD_WIDTH;
            break;
        case TK_PLAY:
            /* the browser leaves to the left, the cover flies into place
               and Now Playing gathers around it */
            f.dur = T_NP_STAGE;
            if (k == ND_HDR)
            {
                f.dur = 130;
                f.dx = -48;
                f.fade = 1;
            }
            else if (k == ND_LIST)
            {
                f.dur = 240;
                f.dx = -LCD_WIDTH;
            }
            else if (k == ND_ART)
            {
                if (role == FX_PAIR)
                    f.dur = T_NP_OPEN;
                else { f.dy = 48; f.fade = 1; }
            }
            else if (k == ND_NPMETA)
            {
                f.delay = 60; f.dur = 220; f.dx = 64; f.fade = 1;
            }
            else if (k == ND_NPPROG)
            {
                f.delay = 120; f.dur = 200; f.dy = 48; f.fade = 1;
            }
            else if (k == ND_NPCHIPS)
            {
                f.delay = 160; f.dur = 200; f.dy = 48; f.fade = 1;
            }
            break;
        case TK_UNPLAY:
            /* the opening flight backwards: Now Playing scatters the way
               it gathered, the cover flies home over a browser that comes
               back from the left; no sheet anywhere */
            f.dur = T_NP_STAGE;
            if (k == ND_HDR)
            {
                f.delay = 90; f.dur = 170; f.dx = -48;
            }
            else if (k == ND_LIST)
            {
                f.delay = 40; f.dur = 260; f.dx = -LCD_WIDTH;
            }
            else if (k == ND_ART && role == FX_PAIR)
                f.dur = T_NP_OPEN;
            else if (k == ND_ART)
                f.dy = 48;
            else if (k == ND_NPMETA)
            {
                f.delay = 40; f.dur = 200; f.dx = 64;
            }
            else if (k == ND_NPPROG)
            {
                f.delay = 20; f.dur = 180; f.dy = 48;
            }
            else if (k == ND_NPCHIPS)
            {
                f.dur = 160; f.dy = 48;
            }
            break;
        case TK_HOME_OPEN:
        case TK_HOME_BACK:
        {
            /* the selected label grows into the section's title while the
               other entries leave to the left one by one and the panel
               moves off to the right; the section's rows come in after.
               Coming back plays it the other way round. */
            bool open = kind == TK_HOME_OPEN;
            f.dur = T_LEVEL;
            if (k == ND_TITLE)
                f.dur = T_MORPH;
            else if (k == ND_HOME)
            {
                f.stagger = HOME_STAGGER;
                f.fade = 0;     /* each row fades on its own step */
                f.delay = open ? 0 : 60;
            }
            else if (k == ND_HPANEL)
            {
                f.dx = 48;
                f.dur = 200;
                f.delay = open ? 0 : 100;
            }
            else if (k == ND_LIST && role != FX_PAIR)
            {
                f.stagger = HOME_STAGGER;
                f.fade = 0;
                f.delay = open ? 60 : 0;
            }
            else if (k == ND_HDR && role != FX_PAIR)
            {
                f.dx = 48;
                f.delay = open ? 120 : 0;
                f.dur = open ? 170 : 130;
            }
            break;
        }
        default:
            break;
    }
    if (f.dur <= 0)
        f.dur = 1;
    return f;
}

/* where a one-sided node comes from, or goes to */
static void node_delta(struct node *n, const struct fx *f)
{
    switch (NKIND(n->id))
    {
        case ND_HDR:
            n->hdr.x += f->dx;
            n->hdr.y += f->dy;
            break;
        case ND_LIST:
            n->list.s.x += f->dx;
            break;
        case ND_SHEET:
            n->sheet.py += f->dy;
            break;
        case ND_BART:
        case ND_ART:
        case ND_QUEUE:
            if (f->off)
                n->rect.x = LCD_WIDTH;
            n->rect.x += f->dx;
            n->rect.y += f->dy;
            break;
        case ND_NPMETA:
        case ND_NPPROG:
        case ND_NPCHIPS:
        case ND_QS:
        case ND_HOME:
        case ND_HPANEL:
        case ND_VIEW:
            n->band.relx += f->dx;
            n->band.rely += f->dy;
            break;
        case ND_SB:
            n->sb.w += f->dx;
            break;
        default:
            break;
    }
}

static int scene_find(const struct node *s, int n, int id)
{
    for (int i = 0; i < n; i++)
        if (s[i].id == id)
            return i;
    return -1;
}

/* where a node's geometry stands, p of the way from one scene to the next */
static void node_blend(const struct node *fr, struct node *to, int p)
{
    switch (NKIND(to->id))
    {
        case ND_HDR:
            to->hdr.x = lerp(fr->hdr.x, to->hdr.x, p);
            to->hdr.y = lerp(fr->hdr.y, to->hdr.y, p);
            break;
        case ND_LIST:
            to->list.act = lerp(fr->list.act, to->list.act, p);
            to->list.s.x = lerp(fr->list.s.x, to->list.s.x, p);
            to->list.s.w = lerp(fr->list.s.w, to->list.s.w, p);
            to->list.s.top = lerp(fr->list.s.top, to->list.s.top, p);
            to->list.s.focus = lerp(fr->list.s.focus, to->list.s.focus, p);
            to->list.s.anchor = lerp(fr->list.s.anchor, to->list.s.anchor, p);
            to->list.s.fol = lerp(fr->list.s.fol, to->list.s.fol, p);
            to->list.s.pas = lerp(fr->list.s.pas, to->list.s.pas, p);
            break;
        case ND_BART:
        case ND_ART:
        case ND_QUEUE:
            to->rect.x = lerp(fr->rect.x, to->rect.x, p);
            to->rect.y = lerp(fr->rect.y, to->rect.y, p);
            to->rect.w = lerp(fr->rect.w, to->rect.w, p);
            to->rect.h = lerp(fr->rect.h, to->rect.h, p);
            to->rect.dim = lerp(fr->rect.dim, to->rect.dim, p);
            break;
        case ND_NPMETA:
        case ND_NPPROG:
        case ND_NPCHIPS:
        case ND_QS:
        case ND_HOME:
        case ND_HPANEL:
            to->band.relx = lerp(fr->band.relx, to->band.relx, p);
            to->band.rely = lerp(fr->band.rely, to->band.rely, p);
            break;
        case ND_SHEET:
            to->sheet.py = lerp(fr->sheet.py, to->sheet.py, p);
            break;
        case ND_SB:
            to->sb.w = lerp(fr->sb.w, to->sb.w, p);
            break;
        case ND_STACK:
            to->stack.x = lerp(fr->stack.x, to->stack.x, p);
            to->stack.y = lerp(fr->stack.y, to->stack.y, p);
            to->stack.lines = lerp(fr->stack.lines, to->stack.lines, p);
            break;
        case ND_TITLE:
            /* its text and its end, home or a section, stay discrete */
            to->title.x = lerp(fr->title.x, to->title.x, p);
            to->title.y = lerp(fr->title.y, to->title.y, p);
            break;
        default:
            break;
    }
}

/* the origin of a new transition is what is on screen right now: with one
   still running, every node is captured mid-flight; snapping it to its
   resting place would jump the frame and restart clocks that the eye has
   already integrated */
static bool cap_held;       /* the scene on screen is already captured */

static void scene_capture(void)
{
    static struct node tmp[SCENE_MAX];
    if (cap_held)
        return;
    int nt = scene_build(tmp);
    if (tk_on)
    {
        int ms = (int)((NOW_US() - tk_t0) / 1000);
        for (int i = 0; i < nt; i++)
        {
            int j = scene_find(sc_b, n_b, tmp[i].id);
            if (j < 0)
                continue;       /* not on screen yet: as built */
            int k = scene_find(sc_a, n_a, tmp[i].id);
            struct fx f = fx_for(tmp[i].id, k >= 0 ? FX_PAIR : FX_IN, tkind);
            int p = ease(clampi((ms - f.delay) * 256 / f.dur, 0, 256));
            struct node from = k >= 0 ? sc_a[k] : sc_b[j];
            if (k < 0)
                node_delta(&from, &f);
            node_blend(&from, &tmp[i], p);
        }
    }
    rb->memcpy(sc_a, tmp, nt * sizeof(tmp[0]));
    n_a = nt;
}

static int vol_vis(void)
{
    if (!vol_shown)
        return 0;
    unsigned long ms = (now_us - vol_t0) / 1000;
    if (ms < T_VOL_SHOW)
        return 256;
    return clampi(256 - (int)(ms - T_VOL_SHOW) * 256 / T_VOL_FADE, 0, 256);
}

/* ---------- the queue ---------- */
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
static struct mp3entry q_id3;
#endif

/* queue rows get their names when they first show: one lookup per track */
static void queue_fill(struct column *c, int k)
{
    struct item *it = &c->items[k];
    struct playlist_track_info info;
    const char *name = "?";
    if (rb->playlist_get_track_info(NULL, (q_first + k) % q_amount, &info) >= 0)
    {
        name = rb->strrchr(info.filename, '/');
        name = name ? name + 1 : info.filename;
#if defined(HAVE_TC_RAMCACHE) && defined(HAVE_DIRCACHE)
        rb->memset(&q_id3, 0, sizeof(q_id3));
        if (rb->tagcache_fill_tags(&q_id3, info.filename) && q_id3.title)
        {
            name = q_id3.title;
            if (q_id3.artist)
                it->sub = arena_str(c->ar, q_id3.artist);
        }
#endif
    }
    it->name = arena_str(c->ar, name);
    if (!it->name)
        it->name = "?";
}

/* a book's chapters stand in for the queue while one plays: the rows are
   bcol's own */
static bool q_book;

/* the queue's column read again, its selection on row sel (-1: the
   track playing). False when there is nothing to list. */
static bool queue_load(int sel)
{
    struct column *c = &qcol;
    int ch = book_live_at(&bcol, playing_id3());
    q_book = ch >= 0 && bcol.count > 1;
    q_amount = rb->playlist_amount();
    if (q_amount <= 0 && !q_book)
        return false;
    rb->memset(c, 0, sizeof(*c));
    c->two = true;
    if (q_book)
    {
        c->kind = K_CHAPTERS;
        c->ar = &barena;
        c->items = bcol.items;
        c->count = bcol.count;
        c->sel = ch;
    }
    else
    {
        c->kind = K_QUEUE;
        c->ar = &qarena;
        qarena.items_used = qarena.str_used = 0;
        int n = MIN(q_amount, (int)(qarena.size / (sizeof(struct item) + 48)));
        c->items = arena_items(&qarena, n);
        rb->memset(c->items, 0, n * sizeof(struct item));
        c->count = n;
        q_first = rb->playlist_get_first_index(NULL);
        c->sel = clampi(sel >= 0 ? sel : rb->playlist_get_display_index() - 1, 0, n - 1);
    }
    c->pos = c->sel * 256;
    c->open_row = c->sel;
    c->open_p = 256;
    c->close_row = -1;
    return true;
}

/* Up next's menu, a row lifted, a rating being set: all let go */
static void qm_reset(void)
{
    qm_open = q_moving = rate_edit = false;
    qm_p = 0;
}

static void queue_show(bool open)
{
    if (open && !queue_load(-1))
        return;
    qm_reset();
    scene_capture();
    q_open = open;
    go(open ? TK_QUEUE_OPEN : TK_QUEUE_CLOSE, open ? "queue open" : "queue close");
}

static void book_start(int k, bool anim);

static void queue_play(void)
{
    if (q_book)
        book_start(qcol.sel, false);
    else
        rb->playlist_start((q_first + qcol.sel) % q_amount, 0, 0);
    queue_show(false);
}

/* ---------- drawing: rounded shapes ---------- */
/* a corner's pixels, (0, 0) the outermost: how much of each the arc
   covers, 0..32, sampled 4 x 4 */
#define CORNER_MAX 16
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
static void fill_r(int x, int y, int w, int h, int r, unsigned c, int alpha)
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
static void round_out(int x, int y, int w, int h, int r, unsigned bg)
{
    r = MIN(MIN(r, w / 2), MIN(h / 2, CORNER_MAX));
    if (r > 0)
        corners(x, y, w, h, r, bg, 256, false);
}

/* ---------- drawing: widgets ---------- */
static void draw_slider(int x, int y, int w, int frac, bool on, bool ed, int al)
{
    int th = ed ? 6 : 4, h = ed ? 18 : 14;
    int ty = y + (h - th) / 2, fw = w * frac / 256, tw = ed ? 6 : 4;
    int r = met->radius ? th / 2 : 0;
    fill_r(x, ty, w, th, r, mix(C_BG, on ? mix(C_SEL, C_ONSEL, 90) : C_SURFACE, al), 256);
    fill_r(x, ty, fw, th, r, mix(C_BG, on ? C_ONSEL : C_ACCENT, al), 256);
    fill_r(x + MIN(fw, w - tw), y, tw, h, met->radius ? tw / 2 : 0,
           mix(C_BG, on ? C_ONSEL : C_FG, al), 256);
}

static void draw_switch(int x, int y, bool val, bool on, int al)
{
    unsigned ink = mix(C_BG, on ? C_ONSEL : C_FG, al);
    if (val)
    {
        fill(x, y, 28, 14, mix(C_BG, on ? C_ONSEL : C_ACCENT, al));
        fill(x + 16, y + 2, 10, 10, mix(C_BG, on ? C_SEL : C_BG, al));
    }
    else
    {
        rb->lcd_set_foreground(ink);
        rb->lcd_drawrect(x, y, 28, 14);
        fill(x + 2, y + 2, 10, 10, ink);
    }
}

/* ---------- drawing: lists ---------- */
static unsigned long info_free_kib, info_size_kib;   /* read as General opens */

/* kib in MB under a GB, then in GB, one decimal under 100 */
static void fmt_size(char *buf, size_t n, unsigned long kib)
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
static const char *info_value(int id, char *buf, size_t n)
{
    char a[16], b[16];
    switch (id)
    {
        case INFO_VERSION:
            return rb->rbversion;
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

static const char *eq_name(void);
static void draw_panel_row(struct column *c, int k, int ox, int y, int w, int h,
                           int cover, int open, int al)
{
    const struct prow *p = &c->ps->rows[k];
    struct item *it = &c->ps->items[k];
    char buf[40];
    unsigned fg = mix(C_BG, mix(C_FG, C_ONSEL, cover), al);
    unsigned muted = mix(C_BG, mix(C_MUTED, C_ONSEL, cover), al);
    bool on = cover > 128;
    int lx = ox + TEXT_INSET + SEL_INDENT * open / 256;
    int ty = y + (h - font_h[F_LIST]) / 2;
    int xr = ox + w - 8;

    if (p->kind == P_HEADER)
    {
        int i = rb->strlcpy(buf, it->name, sizeof(buf));
        for (i = MIN(i, (int)sizeof(buf) - 1); i-- > 0;)
            if (buf[i] >= 'a' && buf[i] <= 'z')
                buf[i] -= 'a' - 'A';
        text(ox + TEXT_INSET, y + 8, buf, F_CAP, mix(C_BG, C_MUTED, al));
        return;
    }
    if (p->kind == P_INFO)
    {
        /* the value on the right, the label cut clear of it; Storage
           opens a view of its own */
        const char *v = info_value(p->off, buf, sizeof(buf));
        int fnt = on ? F_LISTB : F_LIST;
        if (p->off == INFO_STORAGE)
        {
            text_right(xr, ty, ">", F_LIST, fg);
            xr -= text_w(">", F_LIST) + 8;
        }
        int maxw = xr - text_w(v, F_LIST) - 8 - lx, key = FIT_KEY(maxw * 2 + on);
        if (it->fit_w != key)
        {
            it->fit_w = key;
            it->fit_len = fit_len(it->name, fnt, maxw);
        }
        text(lx, ty, fitted(it->name, it->fit_len), fnt, fg);
        text_right(xr, ty, v, F_LIST, muted);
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
        text(lx, y + 3, it->name, F_CAP, fg);
        text_right(xr, y + 17, v, F_LIST, fg);
        draw_slider(lx, y + 19, w - 72 - (lx - ox), fr, on, true, al);
        return;
    }
    /* the widget on the right, the label cut clear of it */
    const struct user_settings *gs = rb->global_settings;
    bool swatch = s && (s->setting == &gs->shell_accent || s->setting == &gs->shell_affiche_cw
                        || s->setting == &gs->shell_ludique_cw);
    /* the Equalizer's link says the preset it is on */
    const char *lv = !s && p->kind == P_LINK && p->lang == LANG_EQUALIZER ? eq_name() : NULL;
    int ww = !s ? text_w(">", F_LIST) + (lv ? text_w(lv, F_LIST) + 8 : 0)
           : set_is(s, F_BOOL_SETTING) ? 28
           : slides ? 80 + text_w(v, F_LIST)
           : text_w(v, F_LIST) + (swatch ? 18 : 0);
    int fnt = on ? F_LISTB : F_LIST;
    int maxw = xr - ww - 8 - lx, key = FIT_KEY(maxw * 2 + on);
    if (it->fit_w != key)
    {
        it->fit_w = key;
        it->fit_len = fit_len(it->name, fnt, maxw);
    }
    text(lx, ty, fitted(it->name, it->fit_len), fnt, fg);
    if (!s)
    {
        text_right(xr, ty, ">", F_LIST, fg);
        if (lv)
            text_right(xr - text_w(">", F_LIST) - 8, ty, lv, F_LIST, muted);
    }
    else if (set_is(s, F_BOOL_SETTING))
        draw_switch(xr - 28, y + (h - 14) / 2, *(bool *)s->setting, on, al);
    else if (slides)
    {
        draw_slider(xr - 72, y + (h - 14) / 2, 72, fr, on, false, al);
        text_right(xr - 80, ty, v, F_LIST, muted);
    }
    else if (swatch)
    {
        int sx = xr - 12, sy = y + (h - 12) / 2;
        if (s->setting == &gs->shell_accent)
        {
            /* the accent's square, ringed where it would sit on itself */
            fill(sx, sy, 12, 12, mix(C_BG, on ? C_ONSEL : C_ACCENT, al));
            if (on)
                fill(sx + 2, sy + 2, 8, 8, mix(C_BG, C_ACCENT, al));
        }
        else
        {
            /* a colorway's ground and accent, halves of one ringed square */
            fill(sx, sy, 12, 12, mix(C_BG, on ? C_ONSEL : C_FG, al));
            fill(sx + 1, sy + 1, 5, 10, C_BG);
            fill(sx + 6, sy + 1, 5, 10, mix(C_BG, C_ACCENT, al));
        }
        text_right(xr - 18, ty, v, F_LIST, fg);
    }
    else
        text_right(xr, ty, v, F_LIST, fg);
}

/* where row a's top sits in a given slot */
static int slot_top(const struct slotpos *s, int above, int f, int ha, int hb)
{
    int centred = s->focus - ha / 2 - f * (ha + hb) / 2 / 256;
    int anchored = s->top + 4 + above;      /* row 0 top for a list at rest */
    int t = lerp(anchored, centred, s->anchor);
    return lerp(t, MIN(anchored, centred), s->fol);
}

/* the rows of a list that is coming in arrive in a staircase, top row
   first; a negative step runs it backwards, for a list on its way out */
static int stagger_p(int st_ms, int st_step, int r)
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

static void draw_stack_back(int x, int y, uint32_t key, const char *file,
                            int lines, int alpha)
{
    int la = lines * alpha / 256;
    if (la)
    {
        stack_edge(x + 4, y + 4, THUMB_S - 1, TN_FAR, la);
        stack_edge(x + 3, y + 3, THUMB_S - 1, TN_EDGE, la);
        stack_edge(x + 1, y + 1, THUMB_S, TN_SHADE, la);
    }
    draw_thumb(x, y, key, 0, 0, file, AH_SETTING, alpha);
}

static void draw_stack_front(int x, int y, bool back, uint32_t key,
                             const char *file, int lines, int alpha)
{
    int la = lines * alpha / 256;
    if (la && back)
        stack_edge(x + 1, y + 1, THUMB_S, TN_BLACK, la);
    draw_thumb(x, y, key, 0, 0, file, AH_SETTING, alpha);
}

/* ---------- drawing: menu rows ---------- */
static const char *const pause_after_name[PAUSE_AFTER_NUM_MODES] = {
    "Off", "This Track", "This Album",
};

/* a star, 11 px wide, row by row; the left half lit up to lit_w px */
static const unsigned short star_rows[10] = {
    0x020, 0x070, 0x070, 0x7ff, 0x3fe, 0x1fc, 0x1fc, 0x3de, 0x38e, 0x603,
};
#define STAR_W      11
#define STAR_STEP   14

static void draw_star(int x, int y, int lit_w, unsigned on, unsigned off)
{
    for (int r = 0; r < 10; r++)
        for (int i = 0; i < STAR_W; i++)
            if (star_rows[r] >> (STAR_W - 1 - i) & 1)
                fill(x + i, y + r, 1, 1, i < lit_w ? on : off);
}

/* five stars for a rating 0..10, a half star a step */
static void draw_stars(int x, int y, int v, unsigned on, unsigned off)
{
    for (int s = 0; s < 5; s++)
    {
        int lit = v >= 2 * s + 2 ? STAR_W : v == 2 * s + 1 ? STAR_W / 2 + 1 : 0;
        draw_star(x + s * STAR_STEP, y, lit, on, off);
    }
}

static int rating_now(void)
{
    struct mp3entry *id3 = playing_id3();
    return rate_edit ? rate_v : id3 ? clampi(id3->rating, 0, 10) : 0;
}

enum { SCR_ROW, SCR_NP, SCR_N };
static bool row_scrolls(const struct column *c);
static bool scr_text(int i, uintptr_t key, int x, int y, int w, const char *s, int f,
                     unsigned fg);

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
    unsigned fg = mix(C_BG, mix(C_FG, C_ONSEL, cover), a);
    unsigned muted = mix(C_BG, mix(C_MUTED, C_ONSEL, cover), a);
    bool on = cover > 128;
    int fnt = on ? F_LISTB : F_LIST;
    int lx = x + TEXT_INSET + SEL_INDENT * open / 256;
    int xr = x + w - 8;
    bool tall = menu_tall(c, k);
    int ly = tall ? y + (h - lead(F_LIST) - font_h[F_ROW2]) / 2 : y + (h - font_h[F_LIST]) / 2;
    if (it->sort == MA_CHAPTERS)
    {
        text_right(xr, ly, ">", F_LIST, fg);
        xr -= text_w(">", F_LIST) + 8;
    }
    int maxw = xr - lx, key = FIT_KEY(maxw * 2 + on);
    if (it->fit_w != key)
    {
        it->fit_w = key;
        it->fit_len = fit_len(it->name, fnt, maxw);
    }
    if (!(it->fit_len >= 0 && k == c->sel && cover == 256 && a == 256 && row_scrolls(c)
          && scr_text(SCR_ROW, (uintptr_t)it->name, lx, ly, maxw, it->name, fnt, fg)))
        text(lx, ly, fitted(it->name, it->fit_len), fnt, fg);
    if (it->sort == MA_PAUSE)
        text(lx, ly + lead(F_LIST), pause_after_name[audio_get_pause_after()], F_ROW2, muted);
    else if (it->sort == MA_RATING)
    {
        /* being set: the unlit ones show the row's ground through */
        unsigned off = mix(C_BG, mix(C_SEP, mix(C_SEL, C_ONSEL, 96), cover), a);
        draw_stars(lx, ly + lead(F_LIST) + (font_h[F_ROW2] - 10) / 2, rating_now(),
                   rate_edit ? fg : muted, off);
    }
}

/* st_step 0: no staircase, the rows fade in place by alpha */
static void draw_column(struct column *c, const struct slotpos *sa,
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
    int top_a = lerp(slot_top(sa, above, f, ha, hb),
                     slot_top(sb, above, f, ha, hb), p) - clip_y;

    /* walk up to the first visible row */
    int k = a, y = top_a;
    while (k > 0 && y > -ROW2_SEL_H)
    {
        k--;
        y -= row_h(c, k);
    }
    bool cut = y < 0;           /* a row runs up past the cut edge */

    /* the selection box slides from row to row, always one row high */
    int bh = row_sel(c);
    if (a == c->sel && panel_slider(c, a) && edit_p)
        bh = row_h(c, a);
    if (c->kind == K_MENU)
        bh = lerp(row_sel_k(c, a), row_sel_k(c, MIN(a + 1, c->count - 1)), f);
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
        int h = row_h(c, k);
        int raw = row_cover(c, k);
        int cover = raw * act / 256;
        int open = row_open(c, k);
        int rp = st_step ? stagger_p(st_ms, st_step, r) : alpha;
        int rx = ox + dist * (256 - rp) / 256;
        if (!rp)
            continue;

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
            queue_fill(c, k);
        unsigned ink = mix(C_FG, C_MUTED, spas * (256 - raw) / 256);
        int fnt = raw > 128 ? F_LISTB : F_LIST;
        /* the indent belongs to the active end of the blend below; scaling
           it by the blend too makes the label drift right while the column
           still slides left, a visible hitch on its last pixels */
        int indent = SEL_INDENT * open / 256;
        /* an album's thumbnail leads its label: the two move as one block */
        int th = thumbs_in(c) ? THUMB_S + THUMB_GAP : 0;
        if (c->kind == K_PLAYLISTS)
            th += STACK_DW;
        /* an episode's state closes its row: a dot when new, a bar under
           way; a book's or a chapter's, a bar under way */
        int ew = c->kind == K_EPISODES || c->kind == K_BOOKS || c->kind == K_CHAPTERS
                 ? EP_W : 0;
        int maxw = w - 2 * TEXT_INSET - indent - th - ew;
        int key = FIT_KEY(maxw * 2 + (fnt == F_LISTB));
        if (it->fit_w != key)
        {
            it->fit_w = key;
            it->fit_len = fit_len(it->name, fnt, maxw);
        }
        /* fitted() has one buffer, which the second line's takes next */
        char lbuf[128];
        const char *label = fitted(it->name, it->fit_len);
        if (label != it->name)
        {
            rb->strlcpy(lbuf, label, sizeof(lbuf));
            label = lbuf;
        }
        int tw = text_w(label, fnt);
        /* the category's label is on its way to the title */
        if (sets_morph && c == &cols[0] && k == c->sel)
            continue;
        const char *sl = NULL;
        int sw = 0;
        char sbuf[96];
        const char *sub = c->two ? row_sub(c, it, sbuf, sizeof(sbuf)) : NULL;
        if (sub)
        {
            if (it->sfit_w != FIT_KEY(maxw) || sub == sbuf)    /* made now: measured now */
            {
                it->sfit_w = FIT_KEY(maxw);
                it->sfit_len = fit_len(sub, F_ROW2, maxw);
            }
            sl = fitted(sub, it->sfit_len);
            sw = text_w(sl, F_ROW2);
        }
        int gx = label_x(sa, sb, p, indent, th + (th ? MAX(tw, sw) : tw)) + rx - ox;
        int ly = c->two ? y + (h - lead(F_LIST) - font_h[F_ROW2]) / 2
                        : y + (h - font_h[F_LIST]) / 2;
        unsigned lc = mix(C_BG, mix(ink, C_ONSEL, cover), rp);
        if (!(it->fit_len >= 0 && k == c->sel && cover == 256 && rp == 256 && row_scrolls(c)
              && scr_text(SCR_ROW, (uintptr_t)it->name, gx + th, ly, maxw, it->name, fnt, lc)))
            text(gx + th, ly, label, fnt, lc);
        if (sl)
        {
            /* passive, without a thumbnail, both lines flush right */
            int bx = th ? gx + th : label_x(sa, sb, p, indent, sw) + rx - ox;
            text(bx, ly + lead(F_LIST), sl, F_ROW2,
                 mix(C_BG, mix(C_MUTED, C_ONSEL, cover), rp));
        }
        /* the row being moved, in Up next or the playlists: up and down
           marks on its end */
        if (k == c->sel && ((c == &qcol && q_moving) || (c == &cols[depth] && pl_moving)))
        {
            unsigned m = mix(C_BG, mix(C_FG, C_ONSEL, cover), rp);
            int mx = rx + w - TEXT_INSET - 8, cy = y + h / 2;
            for (int i = 0; i < 5; i++)
            {
                fill(mx - i, cy - 9 + i, 2, 2, m);
                fill(mx + i, cy - 9 + i, 2, 2, m);
                fill(mx - i, cy + 8 - i, 2, 2, m);
                fill(mx + i, cy + 8 - i, 2, 2, m);
            }
        }
        /* passive, the labels flush right run where the state is */
        if (ew && spas < 128
            && (it->sort == EP_PROG || (it->sort == EP_NEW && c->kind == K_EPISODES)))
        {
            int ex = rx + w - TEXT_INSET - ew, ey = y + h / 2;
            unsigned on = mix(C_ACCENT, C_ONSEL, cover);
            if (it->sort == EP_NEW)
                fill(ex + ew - 7, ey - 3, 7, 7, mix(C_BG, on, rp));
            else
            {
                /* a book: heard of its length, which is in at */
                int32_t done = c->kind == K_BOOKS ? it->at - it->len : it->at;
                int32_t all = c->kind == K_BOOKS ? it->at : it->len;
                int f = all > 0 ? (int)((int64_t)(ew - 4) * done / all) : 0;
                fill(ex + 4, ey - 2, ew - 4, 4,
                     mix(C_BG, mix(C_SEP, mix(C_SEL, C_ONSEL, 96), cover), rp));
                fill(ex + 4, ey - 2, clampi(f, 0, ew - 4), 4, mix(C_BG, on, rp));
            }
        }
        /* covers on their way between a playlist's stack and its rows are
           drawn by the flight */
        bool flying = (c->kind == K_PLAYLISTS && stack_pair && k == c->sel)
                      || (c->kind == K_PLTRACKS && k < 2 && (stack_pair >> k & 1));
        if (th && !flying)
        {
            if (c->kind == K_PLAYLISTS && it->sort == PL_NEW)
            {
                /* New Playlist: a plus on an empty cover */
                int tx = gx, ty = y + (h - THUMB_S) / 2;
                unsigned on = mix(C_BG, C_MUTED, rp);
                fill(tx, ty, THUMB_S, THUMB_S, mix(C_BG, C_SURFACE, rp));
                fill(tx + THUMB_S / 2 - 7, ty + THUMB_S / 2 - 1, 14, 2, on);
                fill(tx + THUMB_S / 2 - 1, ty + THUMB_S / 2 - 7, 2, 14, on);
            }
            else if (c->kind == K_PLAYLISTS)
            {
                int ty = y + (h - THUMB_S - STACK_DH) / 2;
                if (it->file2)
                    draw_stack_back(gx + STACK_BX, ty + STACK_BY, it->key2, it->file2,
                                    256, rp);
                draw_stack_front(gx, ty, it->file2, it->key, it->file, 256, rp);
            }
            /* episodes under way: each one's own, on its show's */
            else if (c->kind == K_EPISODES)
                draw_thumb(gx, y + (h - THUMB_S) / 2, ep_key(it->file), it->key, 0,
                           it->file, AH_EPISODE, rp);
            else
                draw_thumb(gx, y + (h - THUMB_S) / 2, it->key, 0,
                           c->kind == K_BOOKS ? 0 : it->seek, it->file,
                           c->kind == K_SHOWS || c->kind == K_BOOKS ? AH_SHOW : AH_SETTING, rp);
        }
    }
    use_full();
    /* soft edge where the list is cut */
    if (cut)
        fade_band(sx, sx + w, stop, FADE_H);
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

/* title per level: a muted prefix then the name; a section is titled by
   its entry on home, a settings category by the section then its name */
#define SET_PRE "Settings "
static void title_of(int d, const char **pre, const char **name)
{
    *pre = "";
    *name = home_names[section];
    if (section == H_SETTINGS && d >= 1)
    {
        *pre = SET_PRE;
        *name = cols[0].items[cols[0].sel].name;
    }
}

/* where the selected category's label rests on the settings list: what
   its part of the title grows from */
static void sets_label_at(int *x, int *y)
{
    const struct column *c = &cols[0];
    struct slotpos s = slot(0, 0);
    int above = 0;
    for (int i = 0; i < c->sel; i++)
        above += row_h(c, i);
    int h = row_h(c, c->sel);
    *x = s.x + TEXT_INSET + SEL_INDENT;
    *y = slot_top(&s, above, 0, h, h) + (h - font_h[F_LIST]) / 2;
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
enum { TK_DONE, TK_INFO, TK_WARN, TK_ERROR, TK_WAIT, TK_CANCEL, TK_EMPTY };
enum { TI_KIND, TI_PHONES, TI_BATTERY, TI_CHARGING };
#define TOAST_M      8      /* px from the screen's edges */
#define TOAST_H1     40     /* one line */
#define TOAST_H2     54     /* two */
#define TOAST_ICON_X 12     /* in the toast */
#define TOAST_TEXT_X 42
#define TOAST_TEXT_W (LCD_WIDTH - 2 * TOAST_M - TOAST_TEXT_X - 12)
#define TOAST_RISE   8
#define TOAST_BAR    3
#define TOAST_SPAN   (TOAST_H2 + TOAST_M + TOAST_RISE)  /* rows it may cover */
#define T_TOAST_IN   180
#define T_TOAST_OUT  150
#define T_SLIDE      1400   /* ms, an unknown wait's segment across its bar */
#define BAR_UNKNOWN  (-2)
static const short toast_hold[] = { 1500, 2000, 3000, 3000, 2000 };  /* by kind */

#include "shell/toast_art.h"

struct toast {
    char kind, icon;
    char title[64], detail[64];
    int bar;                /* -1 none, 0..256 done, BAR_UNKNOWN */
    unsigned long t0;       /* us, when it came */
};
static struct toast toast;
static bool toast_on;
static bool live;           /* the interface's loop has the screen */
static bool wait_shown;     /* a wait drawn over the frame: the next one clears it */

/* a coverage mask painted in c, vis 0..256 */
static void paint_mask(int x, int y, int w, int h, const unsigned char *m,
                       unsigned c, int vis)
{
    for (int j = 0; j < h; j++, m += w)
    {
        if ((unsigned)(y + j) >= LCD_HEIGHT)
            continue;
        fb_data *d = fb + (y + j) * fb_stride + x;
        for (int i = 0; i < w; i++)
            if (m[i])
                d[i] = mix(d[i], c, (m[i] + (m[i] >> 7)) * vis >> 8);
    }
}

/* c over a rectangle at vis 0..256 */
static void veil(int x, int y, int w, int h, unsigned c, int vis)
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

/* a bar: done 0..256, or a segment sliding by the clock */
static void draw_bar(int x, int y, int w, int frac, unsigned track,
                     unsigned on)
{
    fill(x, y, w, TOAST_BAR, track);
    if (frac != BAR_UNKNOWN)
    {
        fill(x, y, w * clampi(frac, 0, 256) / 256, TOAST_BAR, on);
        return;
    }
    int seg = w / 4, ms = (int)((NOW_US() / 1000) % T_SLIDE);
    int a = -seg + (w + seg) * ms / T_SLIDE;
    int l = MAX(a, 0), r = MIN(a + seg, w);
    fill(x + l, y, r - l, TOAST_BAR, on);
}

static int toast_h(const struct toast *t)
{
    return t->detail[0] ? TOAST_H2 : TOAST_H1;
}

/* the toast with its bottom edge rising dy px to its place, vis 0..256 */
static void toast_draw(const struct toast *t, int dy, int vis)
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
    if (met->radius)
        fill_r(x, y, w, h, met->radius, C_TOAST, vis);
    else
        veil(x, y, w, h, C_TOAST, vis);
    /* what is opaque (the text, the glyphs' cut-outs) fades against the
       toast as it shows over the theme's background */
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
        draw_bar(x, y + h - TOAST_BAR, w, t->bar, mix(under, C_TOAST_TRACK, vis),
                 mix(under, C_TOAST_DONE, vis));
}

/* where the toast is ms after it came: false once gone */
static bool toast_at(const struct toast *t, long ms, int *dy, int *vis)
{
    long hold = toast_hold[(int)t->kind];
    if (ms < T_TOAST_IN)
    {
        int p = ease((int)(ms * 256 / T_TOAST_IN));
        *dy = TOAST_RISE * (256 - p) / 256;
        *vis = p;
        return true;
    }
    *dy = 0;
    ms -= T_TOAST_IN + hold;
    *vis = ms <= 0 ? 256 : 256 - (int)(ms * 256 / T_TOAST_OUT);
    return *vis > 0;
}

/* the text: the first '\n' starts the detail line, else a line too long
   for the toast goes on in it; the core's other splash escapes are
   spaces */
static void toast_text(struct toast *t, const char *s)
{
    char tmp[128], *d = tmp;
    if (*s == '\f')
        s++;
    for (; *s && d < tmp + sizeof(tmp) - 1; s++)
        *d++ = (*s == '\t' || *s == '\r' || *s == '\v' || *s == '\b' || *s == '\f')
               ? ' ' : *s;
    *d = '\0';
    char *nl = rb->strchr(tmp, '\n');
    t->detail[0] = '\0';
    if (nl)
    {
        *nl = '\0';
        for (char *p = nl + 1; *p; p++)
            if (*p == '\n')
                *p = ' ';
        rb->strlcpy(t->detail, fitted(nl + 1, fit_len(nl + 1, F_SUB, TOAST_TEXT_W)),
                    sizeof(t->detail));
    }
    else if (text_w(tmp, F_LIST) > TOAST_TEXT_W)
    {
        char l[2][64];
        int n;
        wrap2(tmp, F_LIST, TOAST_TEXT_W, l, &n, NULL);
        rb->strlcpy(t->title, l[0], sizeof(t->title));
        rb->strlcpy(t->detail, l[1], sizeof(t->detail));
        return;
    }
    rb->strlcpy(t->title, fitted(tmp, fit_len(tmp, F_LIST, TOAST_TEXT_W)),
                sizeof(t->title));
}

/* the interface's own: shown over its frames from the next one */
static void toast_show(int kind, int icon, const char *title, const char *detail)
{
    toast.kind = kind;
    toast.icon = icon;
    toast.bar = -1;
    rb->strlcpy(toast.title, title, sizeof(toast.title));
    rb->strlcpy(toast.detail, detail ? detail : "", sizeof(toast.detail));
    toast.t0 = NOW_US();
    toast_on = true;
}

/* coming in or fading out: frames to draw */
static bool toast_moving(unsigned long now)
{
    if (!toast_on)
        return false;
    long ms = (long)((now - toast.t0) / 1000);
    return ms < T_TOAST_IN || ms >= T_TOAST_IN + toast_hold[(int)toast.kind];
}

/* ms until it starts fading out, while it holds */
static long toast_due(unsigned long now)
{
    long ms = (long)((now - toast.t0) / 1000);
    return T_TOAST_IN + toast_hold[(int)toast.kind] - ms;
}

/* over the frame just drawn */
static void toast_frame(unsigned long now)
{
    int dy, vis;
    if (!toast_on)
        return;
    if (!toast_at(&toast, (long)((now - toast.t0) / 1000), &dy, &vis))
        toast_on = false;
    else
        toast_draw(&toast, dy, vis);
}

/* the core's playlist would not start: the file it keeps the queue in
   could not be written, or the playlist asked for read */
static void play_failed(bool reading)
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
    for (int l = 0; l < h->lines; l++, y += lead(h->font))
        text(x, y, h->ctx[l], h->font, mix(C_BG, C_FG, alpha));
    if (h->sub[0])
    {
        text(x, y, h->sub, F_SUB, mix(C_BG, C_FG, alpha));
        y += lead(F_SUB);
    }
    if (h->count[0])
        text(x, y, h->count, F_SUB, mix(C_BG, C_MUTED, alpha));
    if (h->busy)        /* the work under way, after its name */
        draw_bar(x + text_w(h->count, F_SUB) + 8,
                 y + (font_h[F_SUB] - TOAST_BAR) / 2 + 1, HDR_BAR_W, h->wait,
                 mix(C_BG, C_TRACK, alpha), mix(C_BG, C_ACCENT, alpha));
}

/* ---------- drawing: Now Playing panel ---------- */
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

static void ring_init(void)
{
    nring = annulus(ring, 0, ARRAYLEN(ring), RING_RO, RING_RI, 0, 1023, -1);
    for (int i = 0; i < 3; i++)     /* the speaker's waves: 70 degree arcs */
        nwaves = annulus(waves, nwaves, ARRAYLEN(waves), 7 + 5 * i, 5 + 5 * i,
                         256 - 100, 256 + 100, i);
}

/* blend into a framebuffer pixel; c spread, a 0..32 */
static inline void blend_at(int x, int y, uint32_t c, uint32_t a)
{
    if ((unsigned)x >= LCD_WIDTH || (unsigned)y >= LCD_HEIGHT)
        return;
    fb_data *d = fb + y * fb_stride + x;
    uint32_t b = spread(*d);
    uint32_t o = ((((c - b) * a) >> 5) + b) & M_GRB;
    *d = (fb_data)(o | (o >> 16));
}

/* ---------- scrolling text ---------- */
/* The selected row's cut label, and Now Playing's cut title line, scroll
   after a short pause: left, a gap, and the start comes round to where it
   was; then a longer pause and again. Its edges fade instead of a "...". The frame
   leaves it out and it goes on last, over what is behind it, kept; between
   frames only its own rectangle is drawn again. */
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

static bool col_moving(const struct column *c);

/* the focused list at rest, nothing over it */
static bool row_scrolls(const struct column *c)
{
    if (!rb->global_settings->shell_scroll || tk_on || view || vol_shown || qs_open
        || q_moving || pl_moving || editing || col_moving(c))
        return false;
    if (np_open)
        return qm_open ? c == &qmcol : q_open && c == &qcol;
    return home_on ? c == &hcol : c == &cols[depth];
}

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

/* s at x, y (the clip's) in w, for this frame to put on last; false when
   it does not fit there whole */
static bool scr_text(int i, uintptr_t key, int x, int y, int w, const char *str, int f,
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
    rb->strlcpy(s->s, str, sizeof(s->s));
    s->tw = text_w(s->s, f);
    return true;
}

/* its background as kept, the text over it at its offset, faded at the
   edges: on the left as it leaves, on the right where it is cut */
static void scr_paint(const struct scroller *s)
{
    for (int r = 0; r < s->h; r++)
        rb->memcpy(fb + (s->y + r) * fb_stride + s->x, s->bg + r * s->w,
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

/* the frame's end: what is behind each one kept, and it put on */
static void scr_frame_end(void)
{
    use_full();
    for (int i = 0; i < SCR_N; i++)
    {
        struct scroller *s = &scr[i];
        if (s->frame != scr_frame)
            continue;
        for (int r = 0; r < s->h; r++)
            rb->memcpy(s->bg + r * s->w, fb + (s->y + r) * fb_stride + s->x,
                       s->w * sizeof(fb_data));
        s->off = scr_off(s, now_us);
        scr_paint(s);
    }
}

/* ms until one of them moves, 0 when one is due, -1 when none shows */
static long scr_next(unsigned long now)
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

/* between frames: each one due takes its next step, on its own */
static void scr_step(unsigned long now)
{
    for (int i = 0; i < SCR_N; i++)
    {
        struct scroller *s = &scr[i];
        int off = scr_off(s, now);
        if (s->frame != scr_frame || off == s->off)
            continue;
        s->off = off;
        scr_paint(s);
        rb->lcd_update_rect(s->x, s->y, s->w, s->h);
    }
}

/* a volume as the overlay words it, 0..100 */
static int vol_pct(int v)
{
    int vmin = rb->sound_min(SOUND_VOLUME), vmax = rb->sound_max(SOUND_VOLUME);
    return (v - vmin) * 100 / (vmax - vmin);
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
    rb->lcd_set_foreground(ink);
    for (int i = 0; i < 7; i++)                 /* cone */
        rb->lcd_vline(x + 5 + i, cy - 4 - i, cy + 4 + i);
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

static struct mp3entry *playing_id3(void)
{
    return (rb->audio_status() & AUDIO_STATUS_PLAY) ? rb->audio_current_track() : NULL;
}

static int light_pct(void)
{
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    return (rb->global_settings->brightness - MIN_BRIGHTNESS_SETTING) * 100
           / (MAX_BRIGHTNESS_SETTING - MIN_BRIGHTNESS_SETTING);
#else
    return 100;
#endif
}

/* the track a cover node looks in: the playing or the resume track for NP
   covers, an episode for a show's, NULL for an album's (its tracks are
   searched); false: none */
static bool node_path(const struct node *n, const char **path)
{
    *path = NULL;
    if (n->rect.seek == -4)
    {
        const struct epart *e = ep_art_of(n->rect.key);
        *path = e ? e->path : NULL;
        return e;
    }
    if (n->rect.seek == -3)
    {
        *path = pod_art_path;
        return true;
    }
    if (n->rect.seek == -2)
    {
        *path = resume_path;
        return resume_ok;
    }
    if (n->rect.seek < 0)
    {
        struct mp3entry *id3 = playing_id3();
        if (!id3)
            return false;
        *path = id3->path;
    }
    return true;
}

static int node_how(const struct node *n)
{
    if (n->rect.ukey)
        return AH_EPISODE;
    if (n->rect.seek == -3)
        return AH_SHOW;
    /* the track playing or to resume: a book's is looked for as the
       books' list looks for it, the cache holding one cover per key */
    const char *path;
    if (n->rect.seek < 0 && node_path(n, &path) && path && is_book_file(path))
        return AH_SHOW;
    return AH_SETTING;
}

/* a cover node's pixels */
static void node_art(const struct node *n, struct cover *c)
{
    const char *path;
    if (!node_path(n, &path))
    {
        *c = (struct cover){ .key = n->rect.key, .fade = 256, .none = true };
        return;
    }
    cover_get(n->rect.key, n->rect.ukey, n->rect.seek, path, node_how(n), true, c);
}

/* the full-size cover of a node drawn larger than the cache's covers */
static const fb_data *node_hero(const struct node *n, int w8, int *fade)
{
    const char *path;
    if (w8 <= ART_S * 256 || !node_path(n, &path))
        return NULL;
    /* an episode without a cover: its show's */
    if (n->rect.ukey && art_known_none(n->rect.key))
        return hero_get(n->rect.ukey, n->rect.seek, path, AH_SHOW, fade);
    return hero_get(n->rect.key, n->rect.seek, path, node_how(n), fade);
}

/* the cover between two nodes, its rectangle in 1/256 px and cut above
   y_cut and left of x_cut; with two different albums the second fades in
   over the first.
   The volume ring goes over it while the wheel is in use. On home's panel
   its empty square is the panel's own colour. */
static void draw_art(const struct node *na, const struct node *nb, int mixp,
                     int x8, int y8, int w8, int h8, int a, int x_cut, int y_cut)
{
    char buf[12];
    int vv = vol_vis();
    int cov = a * (256 - vv / 2) / 256;
    unsigned bg = mix(na->rect.panel && nb->rect.panel ? C_SURFACE : C_BG, C_SURFACE, cov);
    int ia = a * (256 - vv) / 256;          /* the cover gives way to the ring */
    bool two = na->rect.key != nb->rect.key;
    struct cover ca = { 0 }, cb;
    node_art(nb, &cb);
    if (two)
        node_art(na, &ca);
    const fb_data *pa = ca.px, *pb = cb.px;
    int fa = ca.fade, fb = cb.fade;
    bool nonea = two && ca.none, noneb = cb.none;
    /* larger than the cache's covers: the full-size one fades in over the
       scaled-up one, which goes once it is opaque */
    int fh = 0;
    const fb_data *ph = node_hero(nb, w8, &fh);
    if (!two)
        mixp = 256;
    int la = pb || ph ? 256 : 256 - mixp;   /* the first layer, under the second */
    bool solid = ia == 256 && ((pa && fa == 256 && la == 256)
                               || (!pa && ((pb && fb == 256) || (ph && fh == 256))
                                   && mixp == 256));

    int x = x8 >> 8, y = y8 >> 8, w = (x8 + w8 + 255) / 256 - x, h = (y8 + h8 + 255) / 256 - y;
    int top = MAX(y, y_cut), left = MAX(x, x_cut);
    if (y + h <= top || x + w <= left)
        return;
    if (!solid)
        fill(left, top, x + w - left, y + h - top, bg);
    int sx0 = bl_x0, sy0 = bl_y0;
    bl_x0 = MAX(bl_x0, x_cut);
    bl_y0 = MAX(bl_y0, y_cut);
    int aa = ia * la / 256, ab = ia * mixp / 256;
    if (ca.under)
        blit_cover(ca.under, ART_S, ca.ukey, x8, y8, w8, h8, aa * ca.ufade / 256);
    if (pa)
        blit_cover(pa, ART_S, ca.key, x8, y8, w8, h8, aa * fa / 256);
    if (cb.under && (!ph || fh < 256))
        blit_cover(cb.under, ART_S, cb.ukey, x8, y8, w8, h8, ab * cb.ufade / 256);
    if (pb && (!ph || fh < 256))
        blit_cover(pb, ART_S, cb.key, x8, y8, w8, h8, ab * fb / 256);
    if (ph)
        blit_cover(ph, HERO_S, nb->rect.key, x8, y8, w8, h8, ab * fh / 256);
    /* the theme's round corners, but where the cover fills home's panel */
    int rr = ((na->rect.panel ? 0 : met->radius) * (256 - mixp)
              + (nb->rect.panel ? 0 : met->radius) * mixp) / 256;
    if (rr)
        round_out(x, y, w, h, rr, C_BG);
    bl_x0 = sx0;
    bl_y0 = sy0;
    /* no cover at all: the note, on the part in view */
    if (mixp >= 128 ? noneb : nonea)
        draw_note(left, MAX(top, 0), MIN(x + w, LCD_WIDTH) - left, y + h - MAX(top, 0),
                  mix(bg, C_MUTED, ia));
    if (!vv)
        return;
    int pct = vol_pct(rb->global_status->volume);
    int va = vv * a / 256, cx = x + w / 2, cy = y + 50;
    draw_gauge(cx, cy, pct, vol_pct(rb->global_settings->volume_limit), va);
    draw_speaker(cx, cy, pct == 0 ? 0 : pct <= 33 ? 1 : pct <= 66 ? 2 : 3, bg, va);
    rb->snprintf(buf, sizeof(buf), "%d%%", pct);
    text(cx - text_w(buf, F_SUB) / 2, cy + RING_RO + 1, buf, F_SUB, mix(bg, C_FG, va));
}

static void draw_np_meta(int x0, int y, int a)
{
    struct mp3entry *id3 = playing_id3();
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
                      : waiting ? rb->strrchr(resume_path, '/') + 1
                      : id3 ? rb->strrchr(id3->path, '/') + 1 : "Nothing playing";
    int rest;
    wrap2(title, F_HEAD, 164, l, &lines, &rest);
    /* the cut line scrolls, on Now Playing at rest */
    bool scroll = rest >= 0 && a == 256 && np_open && !q_open && !tk_on && !view
                  && !vol_shown && !qs_open;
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
    if (waiting)
        return;
    rb->snprintf(buf, sizeof(buf), "%d of %d",
                 rb->playlist_get_display_index(), rb->playlist_amount());
    text(x0 + 140, y, buf, F_CAP, mix(C_BG, C_MUTED, a));
}

/* the playing book's chapter at el ms when it is a part of the file */
static const struct item *file_chapter(const struct mp3entry *id3, long el)
{
    int k = chapter_at(&bcol, id3, el);
    return k >= 0 && bcol.items[k].seek >= 0 ? &bcol.items[k] : NULL;
}

/* transport; a lookup thickens the bar and moves a thumb */
static void draw_np_prog(int x0, int y, int a)
{
    struct mp3entry *id3 = playing_id3();
    char buf[32];
    unsigned long el = id3 ? id3->elapsed : 0, len = id3 ? id3->length : 0;
    if (seek_on)
        el = seek_ms;
    /* a chapter of a file: its own part of it */
    const struct item *fc = file_chapter(id3, el);
    if (fc)
    {
        el = el > (unsigned long)fc->seek ? MIN(el - fc->seek, (unsigned long)fc->len) : 0;
        len = fc->len;
    }
    int fw = len ? (int)(288ull * el / len) : 0;
    int th = met->prog_h + (seek_on ? 2 : 0), ty = y + 2 - th / 2;
    int r = met->radius ? th / 2 : 0;
    fill_r(x0 + 16, ty, 288, th, r, mix(C_BG, C_SURFACE, a), 256);
    fill_r(x0 + 16, ty, fw, th, r, mix(C_BG, C_ACCENT, a), 256);
    if (seek_on)
        fill_r(x0 + 16 + MIN(fw, 284), y - 5, 4, 14, r ? 2 : 0, mix(C_BG, C_FG, a), 256);
    rb->snprintf(buf, sizeof(buf), "%lu:%02lu", el / 60000, el / 1000 % 60);
    text(x0 + 16, y + 10, buf, seek_on ? F_LISTB : F_CAP,
         mix(C_BG, seek_on ? C_FG : C_MUTED, a));
    unsigned long rem = len > el ? len - el : 0;
    rb->snprintf(buf, sizeof(buf), "-%lu:%02lu", rem / 60000, rem / 1000 % 60);
    text_right(x0 + 304, y + 10, buf, F_CAP, mix(C_BG, C_MUTED, a));
}

/* the speed is the core's spoken-word speed: its chip is there only while
   a podcast or an audiobook plays */
static int np_nchips(void)
{
    struct mp3entry *id3 = playing_id3();
    return id3 && rb->dsp_timestretch_available()
           && rb->path_matches_autoresume(id3->path) ? NCHIPS : NCHIPS - 1;
}

static const char *chip_value(int i, char *buf, int n)
{
    struct user_settings *gs = rb->global_settings;
    static const char *const speeds[] = { "1x", "1.25x", "1.5x", "1.75x", "2x" };
    if (i == 0)
        return gs->playlist_shuffle ? "On" : "Off";     /* the setting says Yes / No */
    if (i == 1)
        return rb->option_get_valuestring(chip_set[1], buf, n, gs->repeat_mode);
    return speeds[clampi((gs->podcast_speed - 100) / 25, 0, 4)];
}

/* SELECT on a chip: the next value, applied to what plays and saved */
static void chip_step(int i)
{
    struct user_settings *gs = rb->global_settings;
    if (i == 0)
        rb->option_select_next_val(chip_set[0], false, true);
    else if (i == 1)
    {
        /* off, all, one, as the core's quick screen cycles them */
        int m = gs->repeat_mode == REPEAT_OFF ? REPEAT_ALL
              : gs->repeat_mode == REPEAT_ALL ? REPEAT_ONE : REPEAT_OFF;
        gs->repeat_mode = m;
        if (chip_set[1]->choice_setting->option_callback)
            chip_set[1]->choice_setting->option_callback(m);
    }
    else
    {
        int v = gs->podcast_speed + 25;
        gs->podcast_speed = v > 200 ? 100 : v;
        rb->dsp_set_timestretch(PITCH_SPEED_100 * gs->podcast_speed / 100);
    }
    rb->settings_save();
}

static void draw_np_chips(int x0, int y, int a)
{
    char buf[16];
    int n = np_nchips(), cw = 288 / n;
    rb->lcd_set_foreground(mix(C_BG, C_SEP, a));
    rb->lcd_hline(x0 + 16, x0 + 303, y);
    for (int i = 0; i < n; i++)
    {
        int x = x0 + 16 + i * cw;
        bool on = np_quick && i == np_chip;
        if (on)
            fill_r(x, y + 2, cw, 48, met->radius, mix(C_BG, C_SEL, a), 256);
        text(x + 6, y + (on ? 8 : 6), chip_label[i], F_CAP,
             mix(C_BG, on ? C_ONSEL : C_MUTED, a));
        text(x + 6, y + (on ? 24 : 22), chip_value(i, buf, sizeof(buf)), F_LIST,
             mix(C_BG, on ? C_ONSEL : C_FG, a));
    }
}

/* the queue, over Now Playing; its menu, as a level more: the rows go
   passive on the left, the header names the row the menu is for */
static void draw_queue(int x0, int py)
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
    struct slotpos wide = { x0 + HOME_X - TEXT_INSET, LCD_WIDTH - 2 * (HOME_X - TEXT_INSET),
                            top, 150, 256, 256, 0 };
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

static const struct settings_list *prow_setting(const struct prow *p);
/* Audio Effects is on the quick screen while there is playback */
static bool qs_fx_ok(void) { return rb->audio_status() & AUDIO_STATUS_PLAY; }
static int qs_cells(void) { return qs_page ? 4 : qs_fx_ok() ? 3 : 2; }

/* the settings of the quick screen's Audio Effects, cells 1 to 3 */
static const struct settings_list *qs_fx_set(int i)
{
    return prow_setting(&fx_rows[i == 1 ? 2 : i == 2 ? 3 : 4]);
}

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
        draw_slider(x + 6, y + 23, w - 12, fr, on, false, a);
        return;
    }
    unsigned c = mix(C_BG, on ? C_ONSEL : C_FG, a);
    text(x + 6, y + 21, val, F_LIST, c);
    if (chev)
        text_right(x + w - 8, y + 21, ">", F_LIST, c);
}

/* the quick screen, over everything: Light and Sleep, then Audio Effects */
static void draw_qs(int y, int a)
{
    char buf[24];
    fill(0, y, LCD_WIDTH, LCD_HEIGHT - y, C_BG);
    rb->lcd_set_foreground(mix(C_BG, C_SEP, a));
    rb->lcd_hline(0, LCD_WIDTH - 1, y);
    if (qs_page)
    {
        static const char *const cap[4] = {
            "Equalizer", "Bass Depth", "Ear Fatigue Reduction", "Volume Leveling",
        };
        for (int i = 0; i < 4; i++)
        {
            const char *v;
            if (i)
            {
                const struct settings_list *s = qs_fx_set(i);
                v = rb->option_get_valuestring(s, buf, sizeof(buf), *(int *)s->setting);
            }
            else
                v = eq_name();
            qs_cell(16 + (i & 1) * 144, y + 8 + (i >> 1) * QS_CELL_H, 144, cap[i], v, -1,
                    !i, i == qs_sel, a);
        }
        return;
    }
    int n = qs_cells(), w = (LCD_WIDTH - 32) / n;
    int left = rb->get_sleep_timer();
    if (left > 0)
        rb->snprintf(buf, sizeof(buf), "%d min", (left + 59) / 60);
    else
        rb->strlcpy(buf, "Off", sizeof(buf));
    qs_cell(16, y + 8, w, "Light", NULL, light_pct() * 256 / 100, false, qs_sel == 0, a);
    qs_cell(16 + w, y + 8, w, "Sleep", buf, -1, false, qs_sel == 1, a);
    if (n > 2)
        qs_cell(16 + 2 * w, y + 8, w, "Audio", "Effects", -1, true, qs_sel == 2, a);
}

/* ---------- drawing: home ---------- */
static bool title_morph;    /* this frame the selected label is the title's */

/* the menu, dx off its place; a staircase brings the rows in or takes them
   out to the left. With HOME_BELL, each label sits in by the bell of its
   distance from the selection. A label grows from the list's type to home's bold as the
   selection reaches it: between the two, both are drawn at one height. */
static void draw_home(int dx, int alpha, int st_ms, int st_step)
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
            if (cov == 0 || cov == 256)
                text((x8 + 128) >> 8, (y8 + 128) >> 8, s, cov ? F_HOME : F_LIST,
                     mix(C_BG, C_FG, a));
            else
                text_morph(s, F_LIST, F_HOME, x8, y8, cov, cov, C_FG, a);
        }
        y += h;
    }
}

static void fmt_count(char *buf, size_t n, int v, const char *noun)
{
    const char *pl = v == 1 ? "" : "s";
    if (v >= 1000)
        rb->snprintf(buf, n, "%d,%03d %s%s", v / 1000, v % 1000, noun, pl);
    else
        rb->snprintf(buf, n, "%d %s%s", v, noun, pl);
}

/* the podcast heard last: its cover, its episode under way, and how many
   episodes are waiting overall */
static void draw_pod(int x0, int dy, int a)
{
    char buf[32];
    unsigned ink = mix(C_SURFACE, C_FG, a), muted = mix(C_SURFACE, C_MUTED, a);
    int x = x0 + 24, y = 20 + dy, s = 112, w = 112;
    int fade = 256;
    bool none;
    const fb_data *px = art_get(pod.key, 0, pod.path, AH_SHOW, true, &fade, &none);
    if (!px || fade < 256)
        fill(x, y, s, s, mix(C_SURFACE, C_SEP, a));
    if (px)
        blit_cover(px, ART_S, pod.key, x * 256, y * 256, s * 256, s * 256, a * fade / 256);
    else if (none)
        draw_note(x, y, s, s, muted);
    y += s + 10;
    text(x, y, fitted(pod.show, fit_len(pod.show, F_LISTB, w)), F_LISTB, ink);
    y += lead(F_LISTB);
    if (pod.in_prog)
    {
        text(x, y, fitted(pod.ep, fit_len(pod.ep, F_SUB, w)), F_SUB, ink);
        y += lead(F_SUB);
        /* the one playing counts down */
        struct mp3entry *cur = playing_id3();
        int left = pod.left_min;
        if (cur && !rb->strcasecmp(db_rel(cur->path), db_rel(pod.path)))
            left = (int)((MAX(0, (long)cur->length - (long)cur->elapsed) + 59999) / 60000);
        rb->snprintf(buf, sizeof(buf), "%d min left", left);
        text(x, y, buf, F_SUB, muted);
    }
    rb->snprintf(buf, sizeof(buf), "%d unplayed", pod.unread);
    if (pod.unread)     /* centred in the panel, under the cover */
        text(x + (w - text_w(buf, F_CAP)) / 2, LCD_HEIGHT - 8 - font_h[F_CAP] + dy,
             buf, F_CAP, muted);
}

/* the book heard last: its cover, title, author and time left */
static void draw_book(int x0, int dy, int a)
{
    char buf[32], d[24];
    unsigned ink = mix(C_SURFACE, C_FG, a), muted = mix(C_SURFACE, C_MUTED, a);
    int x = x0 + 24, y = 20 + dy, s = 112, w = 112;
    if (bk.heard)
    {
        int fade = 256;
        bool none;
        const fb_data *px = art_get(bk.key, 0, bk.path, AH_SHOW, true, &fade, &none);
        if (!px || fade < 256)
            fill(x, y, s, s, mix(C_SURFACE, C_SEP, a));
        if (px)
            blit_cover(px, ART_S, bk.key, x * 256, y * 256, s * 256, s * 256, a * fade / 256);
        else if (none)
            draw_note(x, y, s, s, muted);
        y += s + 10;
        text(x, y, fitted(bk.title, fit_len(bk.title, F_LISTB, w)), F_LISTB, ink);
        y += lead(F_LISTB);
        if (bk.author[0])
        {
            text(x, y, fitted(bk.author, fit_len(bk.author, F_SUB, w)), F_SUB, ink);
            y += lead(F_SUB);
        }
        /* the file playing counts down */
        struct mp3entry *cur = playing_id3();
        long left = bk.left_other + bk.left_file;
        if (cur && is_book_file(cur->path) && !rb->strcasecmp(db_rel(cur->path), db_rel(bk.path)))
            left = bk.left_other + MAX(0, (long)cur->length - (long)cur->elapsed);
        dur_str(d, sizeof(d), left);
        rb->snprintf(buf, sizeof(buf), "%s left", d);
        text(x, y, fitted(buf, fit_len(buf, F_SUB, w)), F_SUB, muted);
    }
    fmt_count(buf, sizeof(buf), bk.count, "book");
    text(x + (w - text_w(buf, F_CAP)) / 2, LCD_HEIGHT - 8 - font_h[F_CAP] + dy,
         buf, F_CAP, muted);
}

/* what entry e shows on the panel; Now Playing's cover is a node of its own */
static void draw_hcontent(int e, int x0, int dy, int a)
{
    char buf[32];
    unsigned muted = mix(C_SURFACE, C_MUTED, a);
    int x = x0 + 28, y = 54 + dy;
    switch (e)
    {
        case H_MUSIC:
            if (!lib_tracks)
                break;
            fmt_count(buf, sizeof(buf), lib_albums, "album");
            text(x, y, buf, F_LISTB, muted);
            y += 24;
            fmt_count(buf, sizeof(buf), lib_artists, "artist");
            text(x, y, buf, F_SUB, muted);
            y += 17;
            fmt_count(buf, sizeof(buf), lib_tracks, "track");
            text(x, y, buf, F_SUB, muted);
            break;
        case H_PODCASTS:
            if (pod.any)
                draw_pod(x0, dy, a);
            break;
        case H_BOOKS:
            if (bk.count)
                draw_book(x0, dy, a);
            break;
        case H_PLAYLISTS:
            if (!n_playlists)
                break;
            fmt_count(buf, sizeof(buf), n_playlists, "playlist");
            text(x, y, buf, F_LISTB, muted);
            break;
        default:
            break;      /* Settings: nothing to show */
    }
}

/* the panel, dx off its place, rounded on its left side; each entry's
   content slides a short way and fades with its row's distance from the
   selection, so the wheel moves it the way it moves the menu */
static void draw_hpanel(int dx, int alpha)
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

/* ---------- Time & Date ---------- */
/* One input in focus at the middle, the next peeking below; SELECT confirms
   it and the inputs slide up to the next, PREV / NEXT move between them
   without confirming, MENU leaves and keeps what is set. The title and the
   line under it read what was confirmed. */
enum { CI_FMT, CI_HOUR, CI_MIN, CI_MON, CI_DAY, CI_YEAR, CI_N };
#define CLK_ROW(i)      MIN(i, 3)       /* the date's three fields share a row */
#define CLK_STEP        123             /* from an input's place to the next's */
#define CLK_CX          160
#define DIAL_TOP        92              /* a dial in focus; peeking: 215 */
#define DIAL_R          48
#define T_CLK_SLIDE     320
#define T_CLK_STEP      140
#define T_CLK_FADE      220

struct tween { int from, to; unsigned long t0; short dur; };
static int tw_at(const struct tween *t, unsigned long now)
{
    int ms = (int)((now - t->t0) / 1000);
    return ms >= t->dur ? t->to : lerp(t->from, t->to, ease(ms * 256 / t->dur));
}
static void tw_go(struct tween *t, int to, unsigned long now, int dur)
{
    t->from = tw_at(t, now);
    t->to = to;
    t->t0 = now;
    t->dur = dur;
}
static void tw_set(struct tween *t, int v) { t->from = t->to = v; t->dur = 1; t->t0 = 0; }
static bool tw_moving(const struct tween *t, unsigned long now)
{
    return (int)((now - t->t0) / 1000) < t->dur;
}

static int clk_in;
static int clk_v[CI_N], clk_ok[CI_N];  /* the values, and those confirmed */
static int clk_hacc, clk_macc;          /* the dials' turns, unwrapped */
static struct tm clk_tm0;               /* the clock as it was opened */
static struct tween tw_row, tw_hour, tw_min, tw_seg, tw_field;
static int clk_fade = -1;               /* the numeral fading up, confirmed */
static unsigned long clk_fade_t0;

static const char *const clk_mon[12] = {
    "jan.", "feb.", "mar.", "apr.", "may", "june",
    "july", "aug.", "sept.", "oct.", "nov.", "dec.",
};

static int isqrt(unsigned v);
static int cov64(int e);
static bool play_long, sel_long, menu_long, ep_press;

static int imod(int v, int m) { v %= m; return v < 0 ? v + m : v; }

static int clk_days(int mon, int year)
{
    static const signed char d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return d[mon] + (mon == 1 && leap);
}

static bool clk_moving(void)
{
    unsigned long now = NOW_US();
    return view == V_CLOCK && (tw_moving(&tw_row, now) || tw_moving(&tw_hour, now)
                        || tw_moving(&tw_min, now) || tw_moving(&tw_seg, now)
                        || tw_moving(&tw_field, now)
                        || (clk_fade >= 0 && now - clk_fade_t0 < T_CLK_FADE * 1000ul));
}

static void clk_enter(void)
{
    scene_capture();        /* the transition leaves what is on screen */
    struct tm *tm = rb->get_time();
    clk_tm0 = *tm;
    clk_v[CI_FMT] = rb->global_settings->timeformat ? 1 : 0;
    clk_v[CI_HOUR] = clk_hacc = tm->tm_hour;
    clk_v[CI_MIN] = clk_macc = tm->tm_min;
    clk_v[CI_MON] = clampi(tm->tm_mon, 0, 11);
    clk_v[CI_YEAR] = clampi(tm->tm_year + 1900, 2000, 2099);
    clk_v[CI_DAY] = clampi(tm->tm_mday, 1, clk_days(clk_v[CI_MON], clk_v[CI_YEAR]));
    rb->memcpy(clk_ok, clk_v, sizeof(clk_ok));
    clk_in = CI_FMT;
    clk_fade = -1;
    tw_set(&tw_row, 0);
    tw_set(&tw_hour, clk_hacc * 256);
    tw_set(&tw_min, clk_macc * 256);
    tw_set(&tw_seg, clk_v[CI_FMT] * 256);
    tw_set(&tw_field, 0);
    view = V_CLOCK;
    go(TK_VIEW_OPEN, "clock open");
}

static void clk_close(void)
{
    scene_capture();
    struct tm tm = clk_tm0;
    tm.tm_hour = clk_v[CI_HOUR];
    tm.tm_min = clk_v[CI_MIN];
    tm.tm_mon = clk_v[CI_MON];
    tm.tm_mday = clk_v[CI_DAY];
    tm.tm_year = clk_v[CI_YEAR] - 1900;
    /* untouched, the clock keeps its seconds */
    if (tm.tm_hour != clk_tm0.tm_hour || tm.tm_min != clk_tm0.tm_min
        || tm.tm_mon != clk_tm0.tm_mon || tm.tm_mday != clk_tm0.tm_mday
        || tm.tm_year != clk_tm0.tm_year)
    {
        tm.tm_sec = 0;
        set_day_of_week(&tm);
        set_time(&tm);
    }
    if (rb->global_settings->timeformat != clk_v[CI_FMT])
    {
        rb->global_settings->timeformat = clk_v[CI_FMT];
        rb->settings_save();
    }
    view = V_NONE;
    go(TK_VIEW_CLOSE, "clock close");
}

static void clk_focus(int i)
{
    unsigned long now = NOW_US();
    if (CLK_ROW(i) == 3)
    {
        if (CLK_ROW(clk_in) == 3)
            tw_go(&tw_field, (i - CI_MON) * 256, now, T_CLK_STEP);
        else
            tw_set(&tw_field, (i - CI_MON) * 256);
    }
    if (CLK_ROW(i) != CLK_ROW(clk_in))
        tw_go(&tw_row, CLK_ROW(i) * 256, now, T_CLK_SLIDE);
    if (i == clk_fade)
        clk_fade = -1;
    clk_in = i;
}

static void clk_turn(int dir)
{
    unsigned long now = NOW_US();
    int *v = clk_v;
    switch (clk_in)
    {
        case CI_FMT:
            v[CI_FMT] = dir > 0;
            tw_go(&tw_seg, v[CI_FMT] * 256, now, T_CLK_STEP);
            break;
        case CI_HOUR:
            clk_hacc += dir;
            v[CI_HOUR] = imod(clk_hacc, 24);
            tw_go(&tw_hour, clk_hacc * 256, now, T_CLK_STEP);
            break;
        case CI_MIN:
            clk_macc += dir;
            v[CI_MIN] = imod(clk_macc, 60);
            tw_go(&tw_min, clk_macc * 256, now, T_CLK_STEP);
            break;
        case CI_MON:
            v[CI_MON] = imod(v[CI_MON] + dir, 12);
            break;
        case CI_DAY:
            v[CI_DAY] = 1 + imod(v[CI_DAY] - 1 + dir, clk_days(v[CI_MON], v[CI_YEAR]));
            break;
        default:
            v[CI_YEAR] = 2000 + imod(v[CI_YEAR] - 2000 + dir, 100);
            break;
    }
    v[CI_DAY] = MIN(v[CI_DAY], clk_days(v[CI_MON], v[CI_YEAR]));
}

/* the wheel, SELECT, PREV / NEXT and a short MENU are the screen's */
static bool clk_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rep = b & BUTTON_REPEAT, rel = b & BUTTON_REL;
    switch (base)
    {
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
            if (!rel)
                clk_turn(base == BUTTON_SCROLL_FWD ? 1 : -1);
            return true;
        case BUTTON_SELECT:
            if (rel || rep)
                return true;
            clk_ok[clk_in] = clk_v[clk_in];
            if (clk_in >= CI_MON)       /* a day can follow its month */
                rb->memcpy(&clk_ok[CI_MON], &clk_v[CI_MON], 3 * sizeof(int));
            if (clk_in == CI_HOUR || clk_in == CI_MIN)
            {
                clk_fade = clk_in;
                clk_fade_t0 = NOW_US();
            }
            if (clk_in == CI_YEAR)
                clk_close();
            else
                clk_focus(clk_in + 1);
            return true;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            if (!rel)
                clk_focus(imod(clk_in + (base == BUTTON_RIGHT ? 1 : -1), CI_N));
            return true;
        case BUTTON_MENU:
            if (!rel || menu_long)
                return false;       /* held: the quick screen */
            clk_close();
            return true;
    }
    return false;
}

/* a segment with round ends, anti-aliased; ends and half width in 1/64 px */
static void capsule(int ax, int ay, int bx, int by, int hw, unsigned c, int alpha)
{
    int dx = bx - ax, dy = by - ay;
    int len = MAX(isqrt(dx * dx + dy * dy), 1);
    uint32_t cs = spread(c);
    for (int y = (MIN(ay, by) - hw) >> 6; y <= (MAX(ay, by) + hw) >> 6; y++)
        for (int x = (MIN(ax, bx) - hw) >> 6; x <= (MAX(ax, bx) + hw) >> 6; x++)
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

/* a ray of the dial at deg, from r0 to r1 (1/64 px) */
static void dial_ray(int cx, int cy, int deg, int r0, int r1, int hw, unsigned c, int alpha)
{
    long s = fp14_sin(deg), k = fp14_cos(deg);
    capsule(cx * 64 + (int)(s * r0 >> 14), cy * 64 - (int)(k * r0 >> 14),
            cx * 64 + (int)(s * r1 >> 14), cy * 64 - (int)(k * r1 >> 14), hw, c, alpha);
}

/* twelve ticks; the hour dial's swell around pos (1/256 of a tick), the
   minute dial's stay still over a bar that turns with the value */
static void draw_dial(int cx, int cy, bool hours, int pos, unsigned c, int act, int alpha)
{
    if (!hours)
    {
        int deg = (int)((long)pos * 6 / 256);
        dial_ray(cx, cy, imod(deg, 360), 31 * 64 + 38, 54 * 64 + 26, 154,
                 c, alpha * lerp(128, 192, act) / 256);
    }
    for (int k = 0; k < 12; k++)
    {
        int s = 0;
        if (hours)
        {
            /* the distance to the value, in 1/256 of a tick, around */
            int d = imod(k * 256 - pos, 12 * 256);
            d = MIN(d, 12 * 256 - d);
            /* (1 - d^2 / 2.35)^2: a third at the next tick, none at 1.5 */
            int q = 256 - (int)((long)d * d / 256 * 256 / 602);
            s = q > 0 ? q * q / 256 : 0;
        }
        dial_ray(cx, cy, k * 30, lerp(37 * 64 + 38, 34 * 64, s),
                 lerp(47 * 64 + 38, 56 * 64 + 38, s), lerp(64, 160, s), c, alpha);
    }
}

/* the numeral in a dial; one confirmed fades up out of it */
static void dial_num(int cx, int cy, int which, const char *s, const char *sub, int alpha)
{
    int y = cy + 3 - font_h[F_TITLE] / 2;
    if (clk_fade == which)
    {
        int p = clampi((int)((NOW_US() - clk_fade_t0) / 1000) * 256 / T_CLK_FADE, 0, 256);
        alpha = alpha * (256 - p) / 256;
        y -= 14 * ease(p) / 256;
    }
    if (alpha <= 0)
        return;
    if (sub)
        y -= 6;
    text(cx - text_w(s, F_TITLE) / 2, y, s, F_TITLE, mix(C_BG, C_FG, alpha));
    if (sub)
        text(cx - text_w(sub, F_CAP) / 2, y + font_h[F_TITLE] - 8, sub, F_CAP,
             mix(C_BG, C_MUTED, alpha));
}

/* the place of an input r rows from the one in focus (1/256), its alpha */
static int clk_y(int r, int at, int peek, int *alpha)
{
    if (r < 0)
    {
        *alpha = clampi(256 + 2 * r, 0, 256);
        return at + CLK_STEP * r / 256;
    }
    *alpha = clampi(768 - 2 * r, 0, 256);   /* whole while it peeks */
    if (r <= 256)
        return lerp(at, peek, r);
    return peek + CLK_STEP * (r - 256) / 256;
}

static void draw_clock(int dx, int alpha)
{
    char t[24], d[24];
    unsigned long now = NOW_US();
    int h = clk_ok[CI_HOUR];
    if (clk_ok[CI_FMT])
        rb->snprintf(t, sizeof(t), "%d:%02d %s", (h + 11) % 12 + 1, clk_ok[CI_MIN],
                     h < 12 ? "AM" : "PM");
    else
        rb->snprintf(t, sizeof(t), "%02d:%02d", h, clk_ok[CI_MIN]);
    rb->snprintf(d, sizeof(d), "%s %d, %d", clk_mon[clk_ok[CI_MON]], clk_ok[CI_DAY],
                 clk_ok[CI_YEAR]);
    text(HOME_X + dx, TITLE_Y, t, F_TITLE, mix(C_BG, C_FG, alpha));
    text(HOME_X + dx, HDR_Y, d, F_SUB, mix(C_BG, C_MUTED, alpha));

    int row = tw_at(&tw_row, now);
    for (int i = 0; i < 4; i++)
    {
        int r = i * 256 - row, a;
        if (r <= -256 || r >= 512)
            continue;
        int act = 256 - clampi(r < 0 ? -r : r, 0, 256);
        unsigned ink = mix(C_MUTED, C_ACCENT, act);
        unsigned line = mix(C_MUTED, C_LINE, act);  /* the dials' thin strokes */
        if (i == 0)
        {
            /* 24h | AM/PM: the choice's box slides between the halves */
            int y = clk_y(r, 135, 215, &a);
            a = a * alpha / 256;
            int x0 = HOME_X + dx, w = (LCD_WIDTH - 2 * HOME_X) / 2;
            int sx = x0 + w * tw_at(&tw_seg, now) / 256;
            fill_r(x0, y, 2 * w, 30, met->radius, C_SURFACE, a);
            fill_r(sx, y, w, 30, met->radius, ink, a);
            static const char *const lab[2] = { "24h", "AM/PM" };
            for (int k = 0; k < 2; k++)
            {
                bool on = k == clk_v[CI_FMT];
                text(x0 + k * w + (w - text_w(lab[k], F_LIST)) / 2,
                     y + (30 - font_h[F_LIST]) / 2, lab[k], F_LIST,
                     mix(C_BG, on ? mix(C_FG, C_ONSEL, act) : C_FG, a));
            }
        }
        else if (i < 3)
        {
            int y = clk_y(r, DIAL_TOP, 215, &a);
            a = a * alpha / 256;
            int cy = y + DIAL_R;
            bool hours = i == 1;
            draw_dial(CLK_CX + dx, cy, hours, tw_at(hours ? &tw_hour : &tw_min, now),
                      mix(C_BG, line, a), act, 256);
            int na = act * a / 256;
            char s[4];
            if (hours && clk_v[CI_FMT])
            {
                rb->snprintf(s, sizeof(s), "%d", (clk_v[CI_HOUR] + 11) % 12 + 1);
                dial_num(CLK_CX + dx, cy, CI_HOUR, s, clk_v[CI_HOUR] < 12 ? "AM" : "PM", na);
            }
            else
            {
                rb->snprintf(s, sizeof(s), "%02d", hours ? clk_v[CI_HOUR] : clk_v[CI_MIN]);
                dial_num(CLK_CX + dx, cy, i, s, NULL, na);
            }
        }
        else
        {
            /* month, day, year: the field in focus in the accent, between
               two chevrons */
            int y = clk_y(r, 125, 218, &a);
            a = a * alpha / 256;
            char f[3][8];
            rb->strlcpy(f[0], clk_mon[clk_v[CI_MON]], sizeof(f[0]));
            rb->snprintf(f[1], sizeof(f[1]), "%d", clk_v[CI_DAY]);
            rb->snprintf(f[2], sizeof(f[2]), "%d", clk_v[CI_YEAR]);
            static const char *const gap[3] = { "  ", ",  ", "" };
            int fw[3], cx[3], tw = 0;
            for (int k = 0; k < 3; k++)
            {
                fw[k] = text_w(f[k], F_TITLE);
                tw += fw[k] + text_w(gap[k], F_TITLE);
            }
            int x = CLK_CX + dx - tw / 2;
            int foc = CLK_ROW(clk_in) == 3 ? clk_in - CI_MON : -1;
            unsigned rest = mix(C_MUTED, mix(C_BG, C_FG, 192), act);
            for (int k = 0; k < 3; k++)
            {
                cx[k] = x + fw[k] / 2;
                if (k == foc && C_LINE != C_ACCENT)
                {
                    /* an accent too pale to be ink: the field on it */
                    fill_r(x - 6, y + 2, fw[k] + 12, font_h[F_TITLE] - 2, met->radius,
                           C_ACCENT, a * act / 256);
                    text(x, y, f[k], F_TITLE, mix(C_BG, mix(rest, C_ONSEL, act), a));
                }
                else
                    text(x, y, f[k], F_TITLE, mix(C_BG, k == foc ? ink : rest, a));
                x += fw[k];
                text(x, y, gap[k], F_TITLE, mix(C_BG, rest, a));
                x += text_w(gap[k], F_TITLE);
            }
            if (foc >= 0 && act)
            {
                int fp = tw_at(&tw_field, now), k0 = clampi(fp >> 8, 0, 2);
                int k1 = MIN(k0 + 1, 2), chx = lerp(cx[k0], cx[k1], fp & 255);
                unsigned ch = mix(C_BG, C_MUTED, a * act / 256);
                int ty = y + 2 + font_h[F_TITLE] / 2;
                for (int j = 0; j < 7; j++)
                {
                    fill(chx - j, ty - 38 + j, 2 * j + 1, 1, ch);
                    fill(chx - j, ty + 37 - j, 2 * j + 1, 1, ch);
                }
            }
        }
    }
}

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
        rb->closedir(stor.d[stor.depth]);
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
        struct dirent *e = rb->readdir(stor.d[dp]);
        if (!e)
        {
            rb->closedir(stor.d[dp]);
            if (--stor.depth >= 0)
                stor.path[stor.plen[stor.depth]] = '\0';
            else
                stor_done();
            continue;
        }
        const char *name = e->d_name;
        if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2])))
            continue;
        struct dirinfo info = rb->dir_get_info(stor.d[dp], e);
        if (!(info.attribute & ATTR_DIRECTORY))
        {
            if ((rb->filetype_get_attr(name) & FILE_ATTR_MASK) == FILE_ATTR_AUDIO)
                stor.bytes[stor.kind[dp]] += info.size;
            continue;
        }
        size_t n = stor.plen[dp], l = rb->strlen(name);
        if (dp + 1 >= STOR_DEPTH || n + l + 2 > sizeof(stor.path))
            continue;
        char *p = stor.path + n;
        if (n > 1)
            *p++ = '/';
        rb->memcpy(p, name, l + 1);
        DIR *d = rb->opendir(stor.path);
        if (!d)
        {
            stor.path[n] = '\0';
            continue;
        }
        stor.d[dp + 1] = d;
        stor.plen[dp + 1] = p + l - stor.path;
        stor.kind[dp + 1] = dp ? stor.kind[dp]
                          : !rb->strcasecmp(name, "podcasts") ? SK_PODCASTS
                          : !rb->strcasecmp(name, "audiobooks") ? SK_BOOKS : SK_MUSIC;
        stor.depth++;
    }
}

static bool stor_busy(void)
{
    return view == V_STORAGE
           && (stor.depth >= 0
               || (stor.known && NOW_US() - stor.known_t0 < T_STOR_FADE * 1000ul));
}

static void stor_enter(void)
{
    scene_capture();
    sector_t size, free;
    volume_size(IF_MV(0,) &size, &free);
    stor.size_kib = size;
    stor.free_kib = free;
    /* walked again each time, what was known stays up meanwhile */
    stor_stop();
    rb->memset(stor.bytes, 0, sizeof(stor.bytes));
    rb->strcpy(stor.path, "/");
    stor.plen[0] = 1;
    stor.kind[0] = SK_MUSIC;
    stor.d[0] = rb->opendir("/");
    stor.depth = stor.d[0] ? 0 : -1;
    view = V_STORAGE;
    go(TK_VIEW_OPEN, "storage open");
}

static void stor_close(void)
{
    scene_capture();
    stor_stop();
    view = V_NONE;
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
    if (rb->global_settings->shell_theme != TH_PLAT)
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
    int acc = rb->global_settings->shell_accent, k = SK_PODCASTS;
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
    int th = clampi(rb->global_settings->shell_theme, 0, 2);
    int by = bars[th].y, bh = bars[th].h, gap = bars[th].gap;
    int rad = met->radius ? bh / 2 : 0;
    char a[16], b[16], s[48];

    text(HOME_X + dx, TITLE_Y, "Storage", F_TITLE, mix(C_BG, C_FG, alpha));
    fmt_size(a, sizeof(a), stor.free_kib);
    fmt_size(b, sizeof(b), stor.size_kib);
    rb->snprintf(s, sizeof(s), "%s free of %s", a, b);
    text(HOME_X + dx, HDR_Y, s, F_SUB, mix(C_BG, C_MUTED, alpha));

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
static void tick(void);

static void info_row(const char *lab, const char *val)
{
    if (!val || !val[0] || info.n >= INFO_MAX)
        return;
    info.r[info.n].lab = lab;
    rb->strlcpy(info.r[info.n].val, val, sizeof(info.r[0].val));
    info.n++;
}

static void fmt_length(char *buf, size_t n, unsigned long ms)
{
    unsigned long s = ms / 1000;
    if (s >= 3600)
        rb->snprintf(buf, n, "%lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
    else
        rb->snprintf(buf, n, "%lu:%02lu", s / 60, s % 60);
}

/* a track's, the one playing's as playback has it, any other's read
   from its file */
static void info_track(const char *file)
{
    char buf[48];
    struct mp3entry *id3 = playing_id3();
    if (!id3 || rb->strcmp(db_rel(id3->path), db_rel(file)))
    {
        id3 = &info_id3;
        rb->memset(id3, 0, sizeof(*id3));
        int fd = rb->open(file, O_RDONLY);
        if (fd >= 0)
        {
            rb->get_metadata(id3, fd, file);
            rb->close(fd);
        }
    }
    const char *slash = rb->strrchr(file, '/');
    info.title = "Track Info";
    rb->strlcpy(info.name, id3->title ? id3->title : slash ? slash + 1 : file,
                sizeof(info.name));
    info_row("Artist", id3->artist);
    info_row("Album", id3->album);
    if (id3->albumartist && (!id3->artist || rb->strcmp(id3->albumartist, id3->artist)))
        info_row("Album Artist", id3->albumartist);
    info_row("Genre", id3->genre_string);
    if (id3->year > 0)
    {
        rb->snprintf(buf, sizeof(buf), "%d", id3->year);
        info_row("Year", buf);
    }
    if (id3->tracknum > 0)
    {
        rb->snprintf(buf, sizeof(buf), "%d", id3->tracknum);
        info_row("Track", buf);
    }
    if (id3->discnum > 0)
    {
        rb->snprintf(buf, sizeof(buf), "%d", id3->discnum);
        info_row("Disc", buf);
    }
    if (id3->length)
    {
        fmt_length(buf, sizeof(buf), id3->length);
        info_row("Length", buf);
    }
    if (id3->codectype)
        info_row("Format", rb->get_codec_string(id3->codectype));
    if (id3->bitrate)
    {
        rb->snprintf(buf, sizeof(buf), "%s%u kbps", id3->vbr ? "~" : "", id3->bitrate);
        info_row("Bitrate", buf);
    }
    if (id3->frequency)
    {
        rb->snprintf(buf, sizeof(buf), "%lu.%lu kHz", id3->frequency / 1000,
                     id3->frequency % 1000 / 100);
        info_row("Sample Rate", buf);
    }
    if (id3->filesize)
    {
        fmt_size(buf, sizeof(buf), id3->filesize >> 10);
        info_row("Size", buf);
    }
}

static void cat_filters(const struct column *c, int k, struct column *n);

/* an album's, from the database: its tracks and their length */
static void info_album(const struct column *c, int k)
{
    char buf[48];
    struct column t;
    rb->memset(&t, 0, sizeof(t));
    cat_filters(c, k, &t);
    info.title = "Album Info";
    rb->strlcpy(info.name, c->items[k].name, sizeof(info.name));
    struct tagcache_search tcs;
    int count = 0, year = 0;
    unsigned long len = 0;
    bool tagged = false;
    if (rb->tagcache_search(&tcs, tag_title))
    {
        for (int i = 0; i < t.nfilt; i++)
            rb->tagcache_search_add_filter(&tcs, t.filt_tag[i], t.filt_seek[i]);
        while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
        {
            count++;
            len += MAX(0, rb->tagcache_get_numeric(&tcs, tag_length));
            year = MAX(year, (int)rb->tagcache_get_numeric(&tcs, tag_year));
            if (tagged)
                continue;
            tagged = true;
            if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
                info_row("Artist", sub_buf);
            if (entry_tag(&tcs, tag_genre, sub_buf, sizeof(sub_buf)))
                info_row("Genre", sub_buf);
        }
        rb->tagcache_search_finish(&tcs);
    }
    if (year > 0)
    {
        rb->snprintf(buf, sizeof(buf), "%d", year);
        info_row("Year", buf);
    }
    rb->snprintf(buf, sizeof(buf), "%d", count);
    info_row("Tracks", buf);
    if (len)
    {
        fmt_length(buf, sizeof(buf), len);
        info_row("Length", buf);
    }
}

/* over the menu it came from, which it gives back as it was */
static void info_open(const struct column *c, int k)
{
    scene_capture();
    info.n = info.top = 0;
    if (c->kind == K_ALBUMS)
        info_album(c, k);
    else
        info_track(c->items[k].file);
    view = V_INFO;
    go(TK_VIEW_OPEN, "info open");
}

static int info_rows_shown(void)
{
    return (LCD_HEIGHT - (HDR_Y + font_h[F_SUB] + 12)) / INFO_ROW;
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
            view = V_NONE;
            go(TK_VIEW_CLOSE, "info close");
            return true;
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
            if (!(b & BUTTON_REL))
            {
                int top = clampi(info.top + (base == BUTTON_SCROLL_FWD ? 1 : -1), 0,
                                 MAX(0, info.n - info_rows_shown()));
                if (top != info.top)
                    tick();
                info.top = top;
            }
            return true;
        case BUTTON_SELECT:
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            return true;
    }
    return false;
}

static void draw_info(int dx, int alpha)
{
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    unsigned fg = mix(C_BG, C_FG, alpha), muted = mix(C_BG, C_MUTED, alpha);
    text(x0, TITLE_Y, info.title, F_TITLE, fg);
    text(x0, HDR_Y, fitted(info.name, fit_len(info.name, F_SUB, W)), F_SUB, muted);
    int y = HDR_Y + font_h[F_SUB] + 12;
    for (int i = info.top; i < info.n && y + INFO_ROW <= LCD_HEIGHT; i++, y += INFO_ROW)
    {
        int lw = text_w(info.r[i].lab, F_SUB);
        text(x0, y + 4, info.r[i].lab, F_SUB, muted);
        const char *v = info.r[i].val;
        text_right(x0 + W, y + 2, fitted(v, fit_len(v, F_LIST, W - lw - 12)), F_LIST, fg);
    }
}

/* ---------- keyboard ---------- */
/* A ring of 29 keys around the text, laid out as the click wheel is: the
   thumb on the wheel lights the key under it, and a click anywhere on the
   wheel or SELECT types it. At 12 o'clock the next ring (ABC, abc, 123),
   space at 1, delete at 11, the 26 characters round the rest. Held, the
   wheel's buttons act on what their marks inside the ring show: MENU
   cancels, PLAY finishes, PREV / NEXT move the cursor. */
#define KB_CX       160
#define KB_CY       130
#define KB_RO       107     /* the ring's outer and inner radii */
#define KB_RI       81
#define KB_RM       ((KB_RO + KB_RI) / 2)
#define KB_N        29
#define KB_TOGGLE   0
#define KB_SPACE    1
#define KB_DEL      (KB_N - 1)
#define KB_SPW      160     /* a special key's width, tenths of a degree */
#define KB_CW       120     /* a character's */
#define KB_MAX      48      /* bytes of text */
#define KB_TEXT_W   124     /* the text's room, between the cursor's marks */
#define KB_MARK_D   58      /* the marks' distance from the centre */
#define T_KB_HOLD   600     /* ms a held button takes to act */
#define T_KB_STEP   120     /* ms between two cursor steps, held on */
#define T_KB_LIFT   150     /* ms: a key lit this late before the thumb
                               lifted was slid onto on the way */
enum { KR_UPPER, KR_LOWER, KR_OTHER, KR_N };
/* 123's: digits, what a file's name may hold, é è à ç */
static const char *const kb_other[KB_N - 3] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    ".", ",", "-", "'", "!", "&", "(", ")", "+", "_", "#", "@",
    "\xc3\xa9", "\xc3\xa8", "\xc3\xa0", "\xc3\xa7",
};
static const char *const kb_next_ring[KR_N] = { "abc", "123", "ABC" };

static struct {
    char s[KB_MAX + 1];
    int len, cur;           /* bytes */
    bool presel;            /* the proposed text, which typing replaces */
    int ring, hl;           /* the ring shown, the key lit */
    int hl_prev;            /* the key lit before, since hl_t */
    unsigned long hl_t;
    bool touched;           /* the thumb on the wheel */
    bool typed;             /* a key typed since it came down */
    long down;              /* a wheel button pressed, not yet let go */
    int down_key;           /* the key lit as it went down */
    unsigned long down_t, step_t;
    bool fired;             /* held long enough: it acted */
    long swallow;           /* the button that closed the keyboard, until let go */
    const char *title;
    bool (*done)(const char *s);    /* false: the keyboard stays */
} kb;

/* a key's middle and half its width, tenths of a degree clockwise from
   12 o'clock */
static int kb_mid(int k)
{
    if (k == KB_TOGGLE)
        return 0;
    if (k == KB_SPACE)
        return KB_SPW;
    if (k == KB_DEL)
        return 3600 - KB_SPW;
    return 3 * KB_SPW / 2 + KB_CW / 2 + (k - 2) * KB_CW;
}

static int kb_half(int k)
{
    return (k == KB_TOGGLE || k == KB_SPACE || k == KB_DEL ? KB_SPW : KB_CW) / 2;
}

#ifdef HAVE_WHEEL_POSITION
static int kb_key_at(int a)
{
    if (a < KB_SPW / 2 || a >= 3600 - KB_SPW / 2)
        return KB_TOGGLE;
    if (a < 3 * KB_SPW / 2)
        return KB_SPACE;
    if (a >= 3600 - 3 * KB_SPW / 2)
        return KB_DEL;
    return clampi(2 + (a - 3 * KB_SPW / 2) / KB_CW, 2, KB_DEL - 1);
}

static int kb_adist(int a, int b)
{
    int d = ((a - b) % 3600 + 3600) % 3600;
    return d > 1800 ? 3600 - d : d;
}
#endif

/* key k's text on the ring shown; buf holds a letter */
static const char *kb_key_text(int k, char *buf)
{
    if (kb.ring == KR_OTHER)
        return kb_other[k - 2];
    buf[0] = (kb.ring == KR_UPPER ? 'A' : 'a') + k - 2;
    buf[1] = '\0';
    return buf;
}

/* the angle of (x, y), y down, tenths of a degree clockwise from 12
   o'clock; atan by a quadratic, 0.1 degree off at most */
static int kb_angle(int x, int y)
{
    int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    bool flat = ax > ay;
    int t = flat ? (ay << 12) / ax : (ax << 12) / ay;   /* 0..4096 */
    int u = t * (4096 - t) >> 12, v = 1402 + (380 * t >> 12);
    int a = ((4500 * t + u * v) >> 12) / 10;           /* from the nearer axis */
    if (flat)
        a = 900 - a;                                   /* from the vertical */
    if (x >= 0)
        return y < 0 ? a : 1800 - a;
    return y < 0 ? (3600 - a) % 3600 : 1800 + a;
}

/* a ring's arc: angles a0 to a1 clockwise (equal: all round), radii in px */
struct kb_arc { int a0, a1, ro, ri; unsigned c; };

/* arcs over each other, each pixel covered as much as it is: across the
   ring by its distance from the centre, along it by its angle */
static void kb_arcs(int cx, int cy, const struct kb_arc *l, int n)
{
    int ro = 0, ri = 1 << 14;
    for (int i = 0; i < n; i++)
    {
        ro = MAX(ro, l[i].ro);
        ri = MIN(ri, l[i].ri);
    }
    uint32_t sp[4];
    for (int i = 0; i < n && i < 4; i++)
        sp[i] = spread(l[i].c);
    for (int y = MAX(cy - ro - 1, 0); y <= MIN(cy + ro, LCD_HEIGHT - 1); y++)
    {
        /* half pixels from the centre, which sits on a pixel corner */
        int dy = 2 * (y - cy) + 1;
        int out = (2 * ro + 2) * (2 * ro + 2) - dy * dy;
        if (out <= 0)
            continue;
        int xo = (isqrt(out) + 1) / 2;
        int in = (2 * ri - 2) * (2 * ri - 2) - dy * dy;
        int xi = in > 0 ? isqrt(in) / 2 - 1 : -1;
        fb_data *row = fb + y * fb_stride;
        for (int x = MAX(cx - xo - 1, 0); x <= MIN(cx + xo, LCD_WIDTH - 1); x++)
        {
            int dx = 2 * (x - cx) + 1;
            if (xi > 0 && (dx < 0 ? -dx : dx) < 2 * xi)
                continue;
            int d2 = dx * dx + dy * dy, a = -1;
            for (int i = 0; i < n && i < 4; i++)
            {
                const struct kb_arc *k = &l[i];
                /* 32nds covered: 16 on the edge, a pixel's 32 across it */
                int co = 16 - 4 * (d2 - 4 * k->ro * k->ro) / k->ro;
                int ci = 16 + 4 * (d2 - 4 * k->ri * k->ri) / k->ri;
                int cov = clampi(MIN(co, ci), 0, 32);
                if (!cov)
                    continue;
                if (k->a0 != k->a1)
                {
                    if (a < 0)
                        a = kb_angle(dx, dy);
                    int span = (k->a1 - k->a0 + 3600) % 3600;
                    int u = (a - k->a0 + 3600) % 3600;
                    /* tenths of a degree inside the nearer end, out < 0 */
                    int e = u <= span ? MIN(u, span - u) : -MIN(u - span, 3600 - u);
                    /* to 32nds of a pixel at the ring's middle */
                    int ca = clampi(16 + e * (k->ro + k->ri) * 28 / 1000, 0, 32);
                    cov = cov * ca / 32;
                    if (!cov)
                        continue;
                }
                put_px(row + x, sp[i], cov);
            }
        }
    }
}

static void kb_glyph(int x, int y, const char *s, int f, unsigned c)
{
    int w, h;
    rb->font_getstringsize((const unsigned char *)s, &w, &h, fonts[f]);
    rb->lcd_setfont(fonts[f]);
    rb->lcd_set_foreground(c);
    rb->lcd_putsxy(x - w / 2, y - h / 2, (const unsigned char *)s);
}

static void kb_mask(int x, int y, int w, int h, const unsigned char *m, unsigned c, int vis)
{
    paint_mask(x - w / 2, y - h / 2, w, h, m, c, vis);
}

static bool kb_has_text(void)
{
    for (int i = 0; i < kb.len; i++)
        if (kb.s[i] != ' ')
            return true;
    return false;
}

static void draw_kb(int dx, int alpha)
{
    int cx = KB_CX + dx;
    unsigned pas = mix(C_BG, C_PASSIVE, alpha);
    unsigned spec = mix(C_BG, mix(C_BG, C_PASSIVE, 128), alpha);
    unsigned sel = mix(C_BG, C_SEL, alpha), fg = mix(C_BG, C_FG, alpha);
    unsigned onsel = mix(C_BG, C_ONSEL, alpha);
    text(10 + dx, SB_H + 4, kb.title, F_CAP, mix(C_BG, C_MUTED, alpha));

    int m = kb_mid(kb.hl), h = kb_half(kb.hl);
    struct kb_arc ring[3] = {
        { 0, 0, KB_RO, KB_RI, pas },
        { 3600 - 3 * KB_SPW / 2, 3 * KB_SPW / 2, KB_RO, KB_RI, spec },
        { (m - h + 3600) % 3600, (m + h) % 3600, KB_RO - 1, KB_RI + 1, sel },
    };
    kb_arcs(cx, KB_CY, ring, 3);

    bool chars = kb.hl != KB_TOGGLE && kb.hl != KB_SPACE && kb.hl != KB_DEL;
    for (int k = 0; k < KB_N; k++)
    {
        int deg = kb_mid(k) / 10;
        int x = cx + (int)(KB_RM * fp14_sin(deg) >> 14);
        int y = KB_CY - (int)(KB_RM * fp14_cos(deg) >> 14);
        bool on = k == kb.hl;
        if (k == KB_TOGGLE)
        {
            /* small, an icon more than a word: the selected font at half */
            const char *s = kb_next_ring[kb.ring];
            int w = text_w(s, F_HOME) / 2;
            text_scaled(s, F_HOME, (x - w / 2) << 8, (y - font_h[F_HOME] / 4) << 8,
                        128, 128, on ? C_ONSEL : C_SEL, alpha);
        }
        else if (k == KB_SPACE)
            kb_mask(x, y + 1, ART_KB_SPACE_W, ART_KB_SPACE_H, art_kb_space,
                    on ? C_ONSEL : C_SEL, alpha);
        else if (k == KB_DEL)
            kb_mask(x, y, ART_KB_DELETE_W, ART_KB_DELETE_H, art_kb_delete,
                    on ? C_ONSEL : C_SEL, alpha);
        else
        {
            /* the lit key and its neighbours larger */
            int d = chars ? (k > kb.hl ? k - kb.hl : kb.hl - k) : 2;
            char buf[2];
            kb_glyph(x, y, kb_key_text(k, buf), d == 0 ? F_HOME : d == 1 ? F_LISTB : F_CAP,
                     on ? onsel : fg);
        }
    }

    /* the marks, each where its button is; the one held fills its ring */
    static const struct { int x, y; long b; } mk[4] = {
        { 0, -KB_MARK_D, BUTTON_MENU }, { 0, KB_MARK_D, BUTTON_PLAY },
        { -71, 0, BUTTON_LEFT }, { 71, 0, BUTTON_RIGHT },
    };
    static const unsigned char *const art[4] = {
        art_kb_cancel, art_kb_done, art_kb_left, art_kb_right,
    };
    static const unsigned char aw[4] = {
        ART_KB_CANCEL_W, ART_KB_DONE_W, ART_KB_LEFT_W, ART_KB_RIGHT_W,
    };
    static const unsigned char ah[4] = {
        ART_KB_CANCEL_H, ART_KB_DONE_H, ART_KB_LEFT_H, ART_KB_RIGHT_H,
    };
    unsigned dim = mix(C_BG, C_MUTED, 160);
    for (int i = 0; i < 4; i++)
    {
        int x = cx + mk[i].x, y = KB_CY + mk[i].y;
        bool held = kb.down == mk[i].b && !kb.fired;
        int vis = alpha;
        if (mk[i].b == BUTTON_PLAY && !kb_has_text())
            vis = alpha * 3 / 8;
        if (held)
        {
            int p = (int)MIN((NOW_US() - kb.down_t) / 1000 * 3600 / T_KB_HOLD, 3599ul);
            struct kb_arc a[2] = {
                { 0, 0, 11, 9, pas },
                { 0, MAX(p, 1), 11, 9, sel },
            };
            kb_arcs(x, y, a, 2);
        }
        kb_mask(x, y, aw[i], ah[i], art[i], held ? C_SEL : dim, vis);
    }

    /* the text, scrolled to keep the cursor in its room */
    int fh = font_h[F_HEAD], ty = KB_CY - fh / 2;
    int tw = text_w(kb.s, F_HEAD);
    char pre[KB_MAX + 1];
    rb->strlcpy(pre, kb.s, (size_t)kb.cur + 1);
    int cw = text_w(pre, F_HEAD);
    int x0 = cx - KB_TEXT_W / 2, tx;
    if (tw <= KB_TEXT_W)
        tx = cx - tw / 2;
    else
        tx = x0 - clampi(cw - KB_TEXT_W / 2, 0, tw - KB_TEXT_W);
    if (kb.presel)
        fill(MAX(tx - 3, x0 - 3), ty, MIN(tw, KB_TEXT_W) + 6, fh, pas);
    use_clip(x0 - 3, ty, KB_TEXT_W + 6, fh);
    text(tx - (x0 - 3), 0, kb.s, F_HEAD, fg);
    if (!kb.presel)
        fill(tx + cw - (x0 - 3), 1, 2, fh - 2, sel);
    use_full();
}

static bool kb_word_start(void)
{
    return kb.cur == 0 || kb.s[kb.cur - 1] == ' ';
}

static void kb_clear(void)
{
    kb.s[0] = '\0';
    kb.len = kb.cur = 0;
    kb.presel = false;
}

static void kb_type(int k)
{
    if (k == KB_TOGGLE)
        kb.ring = (kb.ring + 1) % KR_N;
    else if (k == KB_DEL)
    {
        if (kb.presel)
            kb_clear();
        else if (kb.cur > 0)
        {
            int p = kb.cur - 1;
            while (p > 0 && ((unsigned char)kb.s[p] & 0xc0) == 0x80)
                p--;
            rb->memmove(kb.s + p, kb.s + kb.cur, kb.len - kb.cur + 1);
            kb.len -= kb.cur - p;
            kb.cur = p;
        }
        if (kb.ring == KR_LOWER && kb_word_start())
            kb.ring = KR_UPPER;
    }
    else
    {
        char buf[2];
        const char *t = k == KB_SPACE ? " " : kb_key_text(k, buf);
        int n = rb->strlen(t);
        if (kb.presel)
            kb_clear();
        if (kb.len + n > KB_MAX)
            return;
        rb->memmove(kb.s + kb.cur + n, kb.s + kb.cur, kb.len - kb.cur + 1);
        rb->memcpy(kb.s + kb.cur, t, n);
        kb.len += n;
        kb.cur += n;
        /* a word starts in capitals and goes on in small letters */
        if (k == KB_SPACE && kb.ring == KR_LOWER)
            kb.ring = KR_UPPER;
        else if (k != KB_SPACE && kb.ring == KR_UPPER)
            kb.ring = KR_LOWER;
    }
    tick();
    kb.typed = true;
#ifdef HAVE_WHEEL_POSITION
    /* typed with the thumb off the wheel: the next ring is one SELECT away */
    if (!kb.touched)
        kb.hl = KB_TOGGLE;
#endif
}

static void kb_move(int dir)
{
    int c = kb.cur;
    kb.presel = false;
    if (dir < 0 && c > 0)
        while (--c > 0 && ((unsigned char)kb.s[c] & 0xc0) == 0x80)
            ;
    else if (dir > 0 && c < kb.len)
        while (++c < kb.len && ((unsigned char)kb.s[c] & 0xc0) == 0x80)
            ;
    if (c != kb.cur)
        tick();
    kb.cur = c;
}

static void kb_close(void)
{
    kb.swallow = kb.down;   /* its release is not the list's */
    kb.down = 0;
    scene_capture();
    view = V_NONE;
    go(TK_VIEW_CLOSE, "keyboard close");
}

/* the keyboard over the screen, text in it, selected (typing replaces
   it) or not; done gets what was typed, and keeps the keyboard up
   returning false */
static void kb_open(const char *title, const char *text, bool presel,
                    bool (*done)(const char *s))
{
    rb->memset(&kb, 0, sizeof(kb));
    rb->strlcpy(kb.s, text, sizeof(kb.s));
    /* cut too long: on a character, not inside one */
    int n = rb->strlen(kb.s), p = n;
    while (p > 0 && ((unsigned char)kb.s[p - 1] & 0xc0) == 0x80)
        p--;
    if (p > 0 && ((unsigned char)kb.s[p - 1] & 0x80))
    {
        unsigned char lead = kb.s[p - 1];
        if (n - (p - 1) < (lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : 2))
            kb.s[p - 1] = '\0';
    }
    kb.len = kb.cur = rb->strlen(kb.s);
    kb.presel = presel && kb.len;
    kb.ring = kb.presel || kb_word_start() ? KR_UPPER : KR_LOWER;
    kb.hl = KB_TOGGLE;
    kb.title = title;
    kb.done = done;
    scene_capture();
    view = V_KB;
    go(TK_VIEW_OPEN, "keyboard open");
}

static bool kb_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rel = b & BUTTON_REL, rep = b & BUTTON_REPEAT;
    switch (base)
    {
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
#ifndef HAVE_WHEEL_POSITION
            /* no thumb to follow: the turn walks round the ring */
            if (!rel && !kb.down)
            {
                kb.hl = (kb.hl + (base == BUTTON_SCROLL_FWD ? 1 : KB_N - 1)) % KB_N;
                tick();
            }
#endif
            break;
        case BUTTON_SELECT:
            if (!rel && !rep)
                kb_type(kb.hl);
            break;
        case BUTTON_MENU:
        case BUTTON_PLAY:
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            /* the key lit as the button went down is the one typed when it
               comes up: pressing the wheel moves the thumb on it */
            if (!rel && !rep && !kb.down)
            {
                kb.down = base;
                kb.down_key = kb.hl;
                kb.down_t = NOW_US();
                kb.fired = false;
            }
            else if (rel && base == kb.down)
            {
                if (!kb.fired)
                    kb_type(kb.down_key);
                kb.down = 0;
            }
            break;
    }
    return true;
}

/* a button held long enough acts, PREV / NEXT again while held; true
   while one is down */
static bool kb_step(void)
{
    if (view != V_KB || !kb.down)
        return false;
    unsigned long now = NOW_US();
    int dir = kb.down == BUTTON_LEFT ? -1 : kb.down == BUTTON_RIGHT ? 1 : 0;
    if (!kb.fired && now - kb.down_t >= T_KB_HOLD * 1000ul)
    {
        kb.fired = true;
        kb.step_t = now;
        if (kb.down == BUTTON_MENU)
            kb_close();
        else if (kb.down == BUTTON_PLAY)
        {
            if (kb_has_text() && kb.done(kb.s))
                kb_close();
        }
        else
            kb_move(dir);
    }
    else if (kb.fired && dir && now - kb.step_t >= T_KB_STEP * 1000ul)
    {
        kb.step_t = now;
        kb_move(dir);
    }
    return true;
}

#ifdef HAVE_WHEEL_POSITION
/* the key under the thumb, kept until it is a step past its edge; a key
   lit just before the thumb lifted was slid onto, the one before stays.
   true when the lit key changed */
static bool kb_wheel(void)
{
    if (view != V_KB)
        return false;
    int p = rb->wheel_status(), was = kb.hl;
    unsigned long now = NOW_US();
    if (p >= 0)
    {
        int a = (2 * p + 1) * 1800 / 96;    /* the step's middle */
        if (kb.down)
            ;                               /* typed as it went down */
        else if (!kb.touched || kb_adist(a, kb_mid(kb.hl)) > kb_half(kb.hl) + 40)
        {
            int k = kb_key_at(a);
            if (k != kb.hl)
            {
                kb.hl_prev = kb.hl;
                kb.hl = k;
                kb.hl_t = now;
            }
        }
        kb.touched = true;
    }
    else if (kb.touched)
    {
        kb.touched = false;
        if (kb.typed)
            kb.hl = KB_TOGGLE;
        else if (now - kb.hl_t < T_KB_LIFT * 1000ul)
            kb.hl = kb.hl_prev;
        kb.typed = false;
    }
    return kb.hl != was;
}
#endif

/* ---------- making playlists ---------- */
/* New Playlist; Add to Playlist, in a list's menu; Save as Playlist, in
   Up next's; Rename, Move and Delete, in a playlist's */
static void col_place(struct column *c, int s);
static void header_for(int d);
static void start_level(int to, const char *what);
static void reset_column(struct column *n, int level);
static void pl_path(const struct item *it, char *buf, size_t n);

static void pl_name_path(const char *name, const char *ext, char *buf, size_t n)
{
    const char *pd = pl_dir();
    rb->snprintf(buf, n, "%s%s%s.%s", pd, pd[rb->strlen(pd) - 1] == '/' ? "" : "/",
                 name, ext);
}

static bool pl_exists(const char *name)
{
    char path[MAX_PATH];
    pl_name_path(name, "m3u8", path, sizeof(path));
    if (rb->file_exists(path))
        return true;
    pl_name_path(name, "m3u", path, sizeof(path));
    return rb->file_exists(path);
}

static int pl_count(void)
{
    int n = 0;
    DIR *dir = rb->opendir(pl_dir());
    if (dir)
    {
        struct dirent *de;
        while ((de = rb->readdir(dir)))
            n += is_playlist((char *)de->d_name);
        rb->closedir(dir);
    }
    return n;
}

/* list c of playlists, at level d, read again: on the one named sel, else
   on the one it was on, else on the same row */
static void pl_reload(struct column *c, int d, const char *sel)
{
    static char keep[MAX_PATH];
    int s = c->sel;
    if (!sel && s < c->count && c->items[s].sort != PL_NEW)
    {
        rb->strlcpy(keep, c->items[s].name, sizeof(keep));
        sel = keep;
    }
    load_column(c);
    for (int i = 0; sel && i < c->count; i++)
        if (c->items[i].sort != PL_NEW && !rb->strcmp(c->items[i].name, sel))
        {
            s = i;
            break;
        }
    col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
    header_for(d);
}

/* a playlist made, written, renamed or deleted: the lists of playlists read
   again, the current one on the one named sel if given; the tracks listed
   read again when it is their playlist that was written; home's count */
static void pl_sync(const char *written, const char *sel)
{
    for (int d = 0; d <= depth; d++)
    {
        struct column *c = &cols[d];
        if (c->kind == K_PLAYLISTS && !c->pick)
            pl_reload(c, d, d == depth ? sel : NULL);
        else if (c->kind == K_PLTRACKS && written && !rb->strcmp(pl_file, written))
        {
            int s = c->sel;
            load_column(c);
            col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
            header_for(d);
        }
    }
    n_playlists = pl_count();
}

/* s without its spaces at either end, in name; false, said, when a file
   can't be named so */
static bool pl_trim(const char *s, char *name)
{
    while (*s == ' ')
        s++;
    rb->strlcpy(name, s, KB_MAX + 1);
    for (int n = rb->strlen(name); n > 0 && name[n - 1] == ' '; n--)
        name[n - 1] = '\0';
    if (name[0] == '.')
    {
        toast_show(TK_ERROR, TI_KIND, "Can't start with a dot", NULL);
        return false;
    }
    return true;
}

/* the playlist named s made, empty and open to write; its name in name,
   its file in path (MAX_PATH). -1, said, when it can't be. */
static int pl_create(const char *s, char *name, char *path)
{
    if (!pl_trim(s, name))
        return -1;
    if (pl_exists(name))
    {
        toast_show(TK_ERROR, TI_KIND, "Already exists", name);
        return -1;
    }
    rb->mkdir(pl_dir());
    pl_name_path(name, "m3u8", path, MAX_PATH);
    int fd = rb->open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        toast_show(TK_ERROR, TI_KIND, "Couldn't create it", NULL);
    else
        pl_order_add(name, "m3u8");
    return fd;
}

/* a name a file can have, one the keyboard can show whole */
static bool pl_name_ok(const char *s)
{
    if (!s || !s[0] || s[0] == '.' || rb->strlen(s) > KB_MAX)
        return false;
    for (; *s; s++)
        if (rb->strchr("/\\:*?\"<>|", *s))
            return false;
    return true;
}

/* a new playlist's name: hint, when it can be one and is free; else the
   first free "Playlist N" */
static const char *pl_new_name(const char *hint)
{
    static char name[KB_MAX + 1];
    if (pl_name_ok(hint) && !pl_exists(hint))
        return hint;
    int n = 1;
    do
        rb->snprintf(name, sizeof(name), "Playlist %d", n++);
    while (pl_exists(name) && n < 1000);
    return name;
}

/* Add to Playlist: what the menu's row holds, a track, or an artist's, an
   album's, a genre's tracks. The playlists to choose from take the menu's
   place, in the top of its level's memory; those tracks are below. */
static struct {
    const char *file;           /* a track */
    struct column t;            /* or these */
    struct arena ta, pa;        /* the tracks', the playlists' */
} pick;

static void pick_write(int fd)
{
    if (pick.file)
        rb->fdprintf(fd, "%s\n", pick.file);
    for (int i = 0; i < pick.t.count; i++)
        rb->fdprintf(fd, "%s\n", pick.t.items[i].file);
}

static void pick_open(void)
{
    struct column *c = &cols[depth - 1];
    struct arena *a = &arenas[depth];
    bool track = c->kind == K_TRACKS || c->kind == K_PLTRACKS;
    size_t r = (track ? a->size : MIN(a->size / 4, (size_t)32 << 10)) & ~(size_t)15;
    pick.pa = (struct arena){ a->base + a->size - r, r, 0, 0 };
    pick.ta = (struct arena){ a->base, a->size - r, 0, 0 };
    rb->memset(&pick.t, 0, sizeof(pick.t));
    pick.file = track ? c->items[c->sel].file : NULL;
    bool from_pl = c->kind == K_PLTRACKS;
    if (!track)
    {
        pick.t.kind = K_TRACKS;
        pick.t.ar = &pick.ta;
        cat_filters(c, c->sel, &pick.t);
        if (!load_column(&pick.t))
            return;
    }
    /* the menu turns into the playlists */
    scene_capture();
    cap_held = true;
    depth--;
    struct column *n = &cols[depth + 1];
    reset_column(n, depth + 1);
    n->ar = &pick.pa;
    n->kind = K_PLAYLISTS;
    n->pick = true;
    load_column(n);
    /* a playlist's track goes to another one */
    for (int i = 1; from_pl && i < n->count; i++)
    {
        pl_path(&n->items[i], fn_buf, sizeof(fn_buf));
        if (!rb->strcasecmp(fn_buf, pl_file))
        {
            rb->memmove(&n->items[i], &n->items[i + 1], (n->count - i - 1) * sizeof(struct item));
            n->count--;
            break;
        }
    }
    if (n->count > 1)
        col_place(n, 1);    /* the first playlist, New Playlist above it */
    header_for(depth + 1);
    start_level(depth + 1, "add to playlist");
    cap_held = false;
}

/* the tracks at the end of the playlist of row it, on a line of their own */
static void pick_add(const struct item *it)
{
    char path[MAX_PATH], ch = '\n';
    pl_path(it, path, sizeof(path));
    int fd = rb->open(path, O_RDWR);
    bool ok = fd >= 0;
    if (ok)
    {
        if (rb->lseek(fd, 0, SEEK_END) > 0)
        {
            rb->lseek(fd, -1, SEEK_END);
            rb->read(fd, &ch, 1);
            rb->lseek(fd, 0, SEEK_END);
        }
        if (ch != '\n' && ch != '\r')
            rb->write(fd, "\n", 1);
        pick_write(fd);
        ok = rb->close(fd) >= 0;
    }
    toast_show(ok ? TK_DONE : TK_ERROR, TI_KIND, ok ? "Added to playlist" : "Couldn't add to it",
               it->name);
    start_level(depth - 1, "back");
    pl_sync(path, NULL);
}

/* the typed name, its spaces trimmed: a playlist of that name, empty and
   selected in the list; from Add to Playlist, with the tracks, and back on
   their list */
static bool pl_new_done(const char *s)
{
    char name[KB_MAX + 1], path[MAX_PATH];
    int fd = pl_create(s, name, path);
    if (fd < 0)
        return false;
    if (cols[depth].pick)
    {
        pick_write(fd);
        rb->close(fd);
        toast_show(TK_DONE, TI_KIND, "Added to playlist", name);
        depth--;        /* the keyboard closes on the tracks' list */
        pl_sync(path, NULL);
        return true;
    }
    rb->close(fd);
    pl_sync(NULL, name);
    return true;
}

static void pl_new_open(void)
{
    /* an album, an artist, a genre added: its name proposed */
    const char *hint = NULL;
    if (cols[depth].pick)
    {
        const struct column *up = &cols[depth - 1];
        if (up->kind != K_TRACKS && up->kind != K_PLTRACKS)
            hint = up->items[up->sel].name;
    }
    kb_open("New Playlist", pl_new_name(hint), true, pl_new_done);
}

/* the playlist under the menu named s; the menu done, the list on it */
static bool pl_rename_done(const char *s)
{
    struct column *c = &cols[depth - 1];
    const struct item *it = &c->items[c->sel];
    const char *ext = it->name + rb->strlen(it->name) + 1;
    char name[KB_MAX + 1], from[MAX_PATH], to[MAX_PATH];
    if (!pl_trim(s, name))
        return false;
    if (rb->strcmp(name, it->name))
    {
        /* FAT names are one in either case: a change of case is free */
        if (rb->strcasecmp(name, it->name) && pl_exists(name))
        {
            toast_show(TK_ERROR, TI_KIND, "Already exists", name);
            return false;
        }
        pl_path(it, from, sizeof(from));
        pl_name_path(name, ext, to, sizeof(to));
        if (rb->rename(from, to) < 0)
        {
            toast_show(TK_ERROR, TI_KIND, "Couldn't rename it", NULL);
            return false;
        }
        if (rb->file_exists(PL_ORDER))
        {
            rb->snprintf(to, sizeof(to), "%s.%s", name, ext);
            pl_order_write(c, c->sel, to);
        }
    }
    depth--;            /* the keyboard closes on the list */
    pl_sync(NULL, name);
    return true;
}

static void pl_rename_open(void)
{
    const struct column *c = &cols[depth - 1];
    kb_open("Rename Playlist", c->items[c->sel].name, true, pl_rename_done);
}

/* the playlist under the menu deleted, the menu closed on the list */
static void pl_delete(void)
{
    struct column *c = &cols[depth - 1];
    const struct item *it = &c->items[c->sel];
    char path[MAX_PATH];
    pl_path(it, path, sizeof(path));
    bool ok = rb->remove(path) >= 0;
    toast_show(ok ? TK_DONE : TK_ERROR, TI_KIND, ok ? "Deleted" : "Couldn't delete it",
               it->name);
    if (ok && rb->file_exists(PL_ORDER))
        pl_order_write(c, c->sel, NULL);
    start_level(depth - 1, "back");
    if (ok)
        pl_sync(NULL, NULL);
}

/* a playlist file's tracks, by their place in it: in pl_hs, free once a
   list is loaded, where each one's lines start (h) and end (i). A track's
   are the lines since the one before it, with its line breaks; the first
   one's, its #EXTINF lines and its own. */
struct plscan { int n, len; int32_t ls, run; char pfx[7]; bool in, brk; };

/* the line from s->ls ended at at */
static void pl_scan_end(struct plscan *s, int32_t at)
{
    s->in = s->brk = false;
    if (s->pfx[0] != '#')
    {
        if (s->n < PL_TRACKS)
        {
            pl_hs[s->n].h = s->n ? pl_hs[s->n - 1].i : s->run >= 0 ? s->run : s->ls;
            pl_hs[s->n].i = at;
            s->brk = true;
        }
        s->n++;
        s->run = -1;
    }
    else if (s->len == 7 && !rb->strncasecmp(s->pfx, "#EXTINF", 7))
    {
        if (s->run < 0)
            s->run = s->ls;
    }
    else
        s->run = -1;
}

/* the tracks as load_pltracks counts them, a BOM skipped; how many, at
   most PL_TRACKS, -1 when unread; the file's length in size */
static int pl_scan(int fd, int32_t *size)
{
    static char buf[512];
    struct plscan s = { .run = -1 };
    int32_t pos = 0;
    int got;
    if (rb->read(fd, buf, 3) == 3 && !rb->memcmp(buf, "\xef\xbb\xbf", 3))
        pos = 3;
    if (rb->lseek(fd, pos, SEEK_SET) != pos)
        return -1;
    while ((got = rb->read(fd, buf, sizeof(buf))) > 0)
        for (int i = 0; i < got; i++, pos++)
        {
            char ch = buf[i];
            if (ch == '\n' || ch == '\r')
            {
                if (s.in)
                    pl_scan_end(&s, pos + 1);
                else if (s.brk)
                    pl_hs[s.n - 1].i = pos + 1;
            }
            else if (!s.in)
            {
                s.in = true;
                s.ls = pos;
                s.pfx[0] = ch;
                s.len = 1;
            }
            else if (s.len < 7)
                s.pfx[s.len++] = ch;
        }
    if (got < 0)
        return -1;
    if (s.in)
        pl_scan_end(&s, pos);
    *size = pos;
    return MIN(s.n, PL_TRACKS);
}

/* bytes from to to of in, onto out; a line break after them when nl and
   they end without one */
static bool pl_copy(int in, int out, int32_t from, int32_t to, bool nl)
{
    static char buf[512];
    char last = '\n';
    if (rb->lseek(in, from, SEEK_SET) != from)
        return false;
    while (from < to)
    {
        int n = rb->read(in, buf, MIN((int32_t)sizeof(buf), to - from));
        if (n <= 0 || rb->write(out, buf, n) != n)
            return false;
        last = buf[n - 1];
        from += n;
    }
    return !nl || last == '\n' || last == '\r' || rb->write(out, "\n", 1) == 1;
}

/* the open playlist written again, its tracks in list c's order but row
   drop's, each with its lines; those past the list after them, what is
   around them where it was. The file is replaced: the core plays on from
   the one it has open, and finds its track again by name when resumed. */
static bool pl_rewrite(const struct column *c, int drop)
{
    char tmp[MAX_PATH];
    int32_t size = 0;
    int in = rb->open(pl_file, O_RDONLY);
    if (in < 0)
        return false;
    int n = pl_scan(in, &size), out = -1;
    bool ok = n > 0 && n >= c->count;    /* else changed since it was read */
    if (ok)
    {
        rb->snprintf(tmp, sizeof(tmp), "%s.tmp", pl_file);
        out = rb->open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        ok = out >= 0 && pl_copy(in, out, 0, pl_hs[0].h, false);
    }
    for (int j = 0; ok && j < n; j++)
    {
        int t = j < c->count ? c->items[j].idx : j;
        ok = j == drop || pl_copy(in, out, pl_hs[t].h, pl_hs[t].i, true);
    }
    ok = ok && pl_copy(in, out, pl_hs[n - 1].i, size, true);
    if (out >= 0)
        ok = rb->close(out) >= 0 && ok;
    rb->close(in);
    if (ok)
        ok = rb->remove(pl_file) >= 0 && rb->rename(tmp, pl_file) >= 0;
    else if (out >= 0)
        rb->remove(tmp);
    return ok;
}

/* the track under the menu out of its playlist, the menu closed on it */
static void pl_track_remove(void)
{
    start_level(depth - 1, "back");
    if (!pl_rewrite(&cols[depth], cols[depth].sel))
        toast_show(TK_ERROR, TI_KIND, "Couldn't remove it", NULL);
    pl_sync(pl_file, NULL);
}

/* a playlist lifted, or a playlist's track: the wheel moves it among the
   others, under New Playlist; SELECT drops it there, MENU puts it back.
   Nothing else acts. */
static bool pl_move_handle(long b)
{
    struct column *c = &cols[depth];
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rel = b & BUTTON_REL, rep = b & BUTTON_REPEAT;
    int k = c->sel;
    if ((base == BUTTON_SCROLL_FWD || base == BUTTON_SCROLL_BACK) && !rel)
    {
        int nk = k + (base == BUTTON_SCROLL_FWD ? 1 : -1);
        if (nk < (c->kind == K_PLAYLISTS) || nk >= c->count)
            return true;
        struct item t = c->items[k];
        c->items[k] = c->items[nk];
        c->items[nk] = t;
        tick();
        select_row(c, nk);
    }
    else if (base == BUTTON_SELECT && !rel && !rep)
    {
        pl_moving = false;
        if (k != pl_move_from && c->kind == K_PLAYLISTS)
            pl_order_write(c, -1, NULL);
        else if (k != pl_move_from)
        {
            if (!pl_rewrite(c, -1))
                toast_show(TK_ERROR, TI_KIND, "Couldn't move it", NULL);
            pl_sync(pl_file, NULL);
        }
        tick();
    }
    else if (base == BUTTON_MENU && rel)
    {
        int f = pl_move_from;
        struct item t = c->items[k];
        if (k > f)
            rb->memmove(&c->items[f + 1], &c->items[f], (k - f) * sizeof(t));
        else
            rb->memmove(&c->items[k], &c->items[k + 1], (f - k) * sizeof(t));
        c->items[f] = t;
        pl_moving = false;
        tick();
        select_row(c, f);
    }
    return true;
}

/* Up next, as it plays, in a new playlist named s; its menu done */
static bool q_save_done(const char *s)
{
    char name[KB_MAX + 1], path[MAX_PATH];
    int fd = pl_create(s, name, path);
    if (fd < 0)
        return false;
    struct playlist_track_info info;
    int amount = rb->playlist_amount(), first = rb->playlist_get_first_index(NULL);
    for (int i = 0; i < amount; i++)
        if (rb->playlist_get_track_info(NULL, (first + i) % amount, &info) >= 0)
            rb->fdprintf(fd, "%s\n", info.filename);
    rb->close(fd);
    toast_show(TK_DONE, TI_KIND, "Playlist saved", name);
    qm_reset();
    pl_sync(NULL, NULL);
    return true;
}

/* ---------- Equalizer ---------- */
/* five bands on the core's first five, a preset or Custom's own gains; the
   precut follows the highest gain so nothing clips. The core's bands and
   their menus stay as they were for whoever wants ten */
#define EQ_N            5
#define EQ_MAXDB        12
#define T_EQ_MOVE       200
#define T_EQ_SUB        260
enum { EP_OFF, EP_BASS, EP_TREBLE, EP_VOCAL, EP_LOUD, EP_CUSTOM, EP_N };
static const char *const ep_name[EP_N] = {
    "Off", "Bass Boost", "Treble Boost", "Vocal", "Loudness", "Custom",
};
static const signed char ep_gain[EP_CUSTOM][EQ_N] = {
    { 0, 0, 0, 0, 0 }, { 6, 4, 0, 0, 0 }, { 0, 0, 0, 3, 6 },
    { -2, 0, 4, 3, 0 }, { 6, 2, -1, 1, 5 },
};
static const short eq_hz[EQ_N] = { 60, 250, 1000, 4000, 12000 };
static const char *const eq_lab[EQ_N] = { "60", "250", "1k", "4k", "12k" };
static const char *const eq_hzs[EQ_N] = { "60 Hz", "250 Hz", "1 kHz", "4 kHz", "12 kHz" };

static struct {
    int sel;                    /* the preset in focus */
    bool custom;                /* Custom open */
    int band;                   /* its band in focus */
    int g[EQ_N];                /* Custom's gains */
    struct tween curve[EQ_N];   /* what the curve and knobs show, dB * 256 */
    struct tween scroll, sub;   /* the list's offset, px; Custom's share */
    /* opened from the quick screen's Audio Effects: what was under it,
       back as it was when the view closes */
    bool from_qs, np, home;
    int view;
} eq;
static void makeup_to(int cb);
static void makeup_step(bool now);

/* Custom's gains, five bits a band */
static void eq_custom_get(int g[EQ_N])
{
    unsigned v = rb->global_settings->shell_eq_custom;
    for (int i = 0; i < EQ_N; i++)
    {
        int f = (v >> (5 * i)) & 31;
        g[i] = f & 16 ? f - 32 : f;
    }
}

static void eq_custom_put(const int g[EQ_N])
{
    unsigned v = 0;
    for (int i = 0; i < EQ_N; i++)
        v |= (unsigned)(g[i] & 31) << (5 * i);
    rb->global_settings->shell_eq_custom = v;
}

static void eq_gains(int p, int g[EQ_N])
{
    if (p == EP_CUSTOM)
        eq_custom_get(g);
    else
        for (int i = 0; i < EQ_N; i++)
            g[i] = ep_gain[p][i];
}

/* the preset the core's settings are; Custom when they are none */
static int eq_current(void)
{
    const struct user_settings *gs = rb->global_settings;
    if (!gs->eq_enabled)
        return EP_OFF;
    for (int p = EP_BASS; p < EP_CUSTOM; p++)
    {
        int i = 0;
        for (; i < EQ_NUM_BANDS; i++)
        {
            const struct eq_band_setting *b = &gs->eq_band_settings[i];
            if (b->gain != (i < EQ_N ? ep_gain[p][i] * 10 : 0)
                || (i < EQ_N && b->cutoff != eq_hz[i]))
                break;
        }
        if (i == EQ_NUM_BANDS)
            return p;
    }
    return EP_CUSTOM;
}

static const char *eq_name(void)
{
    return ep_name[eq_current()];
}

/* the gains to the core, heard at once; the bands past five go quiet */
static void eq_set(const int g[EQ_N])
{
    struct user_settings *gs = rb->global_settings;
    int top = 0;
    for (int i = 0; i < EQ_NUM_BANDS; i++)
    {
        struct eq_band_setting *b = &gs->eq_band_settings[i];
        if (i < EQ_N)
        {
            b->type = !i ? EQ_FILTER_LOW_SHELF
                    : i == EQ_N - 1 ? EQ_FILTER_HIGH_SHELF : EQ_FILTER_PEAK;
            b->cutoff = eq_hz[i];
            b->q = 7;
            b->gain = g[i] * 10;
            top = MAX(top, b->gain);
        }
        else
            b->gain = 0;
    }
    gs->eq_precut = top;
    gs->eq_enabled = true;
    dsp_eq_enable(true);
    dsp_set_eq_precut(top);
    makeup_to(dsp_makeup());
    for (int i = 0; i < EQ_NUM_BANDS; i++)
        dsp_set_eq_coefs(i, &gs->eq_band_settings[i]);
}

/* the curve's place, by theme; the list under it */
static const short eq_cy[3] = { 74, 84, 72 };
#define EQ_CH           48
#define EQ_LIST_Y       (eq_cy[clampi(rb->global_settings->shell_theme, 0, 2)] + EQ_CH + 10)

/* the list's offset that keeps a row above the one in focus; the last row
   stops 8 px over the bottom */
static int eq_scroll_for(int sel)
{
    int content = EP_N * ROW_H + ROW_SEL_H - ROW_H + 8;
    int room = LCD_HEIGHT - EQ_LIST_Y;
    return clampi((sel - 1) * ROW_H, 0, MAX(content - room, 0));
}

/* the curve to the preset in focus, the list after it */
static void eq_aim(unsigned long now)
{
    int g[EQ_N];
    if (eq.sel == EP_CUSTOM)
        rb->memcpy(g, eq.g, sizeof(g));
    else
        eq_gains(eq.sel, g);
    for (int i = 0; i < EQ_N; i++)
        tw_go(&eq.curve[i], g[i] * 256, now, T_EQ_MOVE);
    tw_go(&eq.scroll, eq_scroll_for(eq.sel), now, T_EQ_MOVE);
}

static bool eq_moving(void)
{
    if (view != V_EQ)
        return false;
    unsigned long now = NOW_US();
    bool m = tw_moving(&eq.scroll, now) || tw_moving(&eq.sub, now);
    for (int i = 0; i < EQ_N; i++)
        m |= tw_moving(&eq.curve[i], now);
    return m;
}

/* the view, over what the caller has just captured */
static void eq_open(void)
{
    eq.sel = eq_current();
    eq.custom = false;
    eq_custom_get(eq.g);
    int g[EQ_N];
    eq_gains(eq.sel, g);
    for (int i = 0; i < EQ_N; i++)
        tw_set(&eq.curve[i], g[i] * 256);
    tw_set(&eq.scroll, eq_scroll_for(eq.sel));
    tw_set(&eq.sub, 0);
    view = V_EQ;
    go(TK_VIEW_OPEN, "eq open");
}

static void eq_enter(void)
{
    scene_capture();
    eq.from_qs = false;
    eq_open();
}

static void eq_close(void)
{
    scene_capture();
    if (eq.from_qs)
    {
        /* back to the quick screen's Audio Effects, over what it was over */
        view = eq.view;
        np_open = eq.np;
        home_on = eq.home;
        qs_open = true;
        qs_page = 1;
        qs_sel = 0;
        eq.from_qs = false;
    }
    else
        view = V_NONE;
    go(TK_VIEW_CLOSE, "eq close");
}

/* Custom: its gains heard as they are set, kept as it closes */
static void eq_custom_open(bool open)
{
    unsigned long now = NOW_US();
    if (open)
    {
        eq_custom_get(eq.g);
        eq_set(eq.g);
    }
    else
    {
        eq_custom_put(eq.g);
        rb->settings_save();
    }
    eq.custom = open;
    tw_go(&eq.sub, open ? 256 : 0, now, T_EQ_SUB);
    eq_aim(now);
    session_mark(open ? "eq custom" : "eq list");
}

/* the wheel, SELECT, PREV / NEXT and a short MENU are the screen's */
static bool eq_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rel = b & BUTTON_REL, rep = b & BUTTON_REPEAT;
    unsigned long now = NOW_US();
    switch (base)
    {
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
        {
            if (rel)
                return true;
            int dir = base == BUTTON_SCROLL_FWD ? 1 : -1;
            if (eq.custom)
            {
                int v = clampi(eq.g[eq.band] + dir, -EQ_MAXDB, EQ_MAXDB);
                if (v != eq.g[eq.band])
                {
                    eq.g[eq.band] = v;
                    tick();
                    eq_set(eq.g);
                    tw_go(&eq.curve[eq.band], v * 256, now, T_EQ_MOVE);
                }
            }
            else
            {
                int s = clampi(eq.sel + dir, 0, EP_N - 1);
                if (s != eq.sel)
                {
                    eq.sel = s;
                    tick();
                    eq_aim(now);
                }
            }
            return true;
        }
        case BUTTON_SELECT:
            if (rel || rep)
                return true;
            if (eq.custom)
                eq_custom_open(false);
            else if (eq.sel == EP_CUSTOM)
                eq_custom_open(true);
            else
            {
                if (eq.sel == EP_OFF)
                {
                    rb->global_settings->eq_enabled = false;
                    dsp_eq_enable(false);
                    makeup_to(dsp_makeup());
                }
                else
                {
                    int g[EQ_N];
                    eq_gains(eq.sel, g);
                    eq_set(g);
                }
                rb->settings_save();
                session_mark("eq preset");
            }
            return true;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            if (!rel && eq.custom)
            {
                int k = clampi(eq.band + (base == BUTTON_RIGHT ? 1 : -1), 0, EQ_N - 1);
                if (k != eq.band)
                {
                    eq.band = k;
                    tick();
                }
            }
            return true;
        case BUTTON_MENU:
            if (!rel || menu_long)
                return false;       /* held: the quick screen */
            if (eq.custom)
                eq_custom_open(false);
            else
                eq_close();
            return true;
    }
    return false;
}

/* a mark of the curve's: a dot where it is round, a square elsewhere */
static void eq_mark(int x, int y, unsigned c, int alpha)
{
    int r = met->radius ? 4 : 0;
    fill_r(x - 4, y - 4, 8, 8, r, c, alpha);
    fill_r(x - 2, y - 2, 4, 4, r / 2, C_BG, alpha);
}

/* the list of presets under the curve of the one in focus */
static void draw_eq_list(int dx, int alpha)
{
    unsigned long now = NOW_US();
    int cy = eq_cy[clampi(rb->global_settings->shell_theme, 0, 2)], mid = cy + EQ_CH / 2;
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    unsigned trk = mix(C_BG, C_FG, 31), acc = C_ACCENT;

    text(x0, TITLE_Y, "Equalizer", F_TITLE, mix(C_BG, C_FG, alpha));

    /* the curve: Catmull-Rom through the bands, 3 px a dB, in 1/64 px */
    fill_a(x0, mid, W, 1, trk, alpha);
    int px[EQ_N], py[EQ_N];
    for (int i = 0; i < EQ_N; i++)
    {
        int v = clampi(tw_at(&eq.curve[i], now), -10 * 256, 10 * 256);
        px[i] = (x0 + 8 + (W - 16) * i / (EQ_N - 1)) * 64;
        py[i] = mid * 64 - v * 3 / 4;
    }
    int lx = px[0], ly = py[0];
    for (int i = 0; i < EQ_N - 1; i++)
    {
        int p0 = py[MAX(i - 1, 0)], p1 = py[i], p2 = py[i + 1], p3 = py[MIN(i + 2, EQ_N - 1)];
        for (int s = 1; s <= 12; s++)
        {
            /* t in 1/12 */
            long t = s, t2 = t * t, t3 = t2 * t;
            long y = (2L * p1 * 1728 + (p2 - p0) * t * 144 + (2L * p0 - 5L * p1 + 4L * p2 - p3) * t2 * 12
                      + (3L * p1 - p0 - 3L * p2 + p3) * t3) / 3456;
            int x = px[i] + (px[i + 1] - px[i]) * s / 12;
            capsule(lx, ly, x, (int)y, 96, acc, alpha);
            lx = x;
            ly = (int)y;
        }
    }
    for (int i = 0; i < EQ_N; i++)
        eq_mark(px[i] / 64, (py[i] + 32) / 64, acc, alpha);

    /* the presets, the active one checked; rows leaving the top fade */
    int on = eq_current(), top = EQ_LIST_Y;
    int y = top - tw_at(&eq.scroll, now);
    for (int k = 0; k < EP_N && y < LCD_HEIGHT; k++)
    {
        bool sel = k == eq.sel;
        int h = sel ? ROW_SEL_H : ROW_H;
        int ra = alpha * clampi((y - (top - ROW_H)) * 256 / ROW_H, 0, 256) / 256;
        if (ra > 0)
        {
            unsigned ink = sel ? C_ONSEL : C_FG;
            if (sel)
                fill_r(x0 - 4, y, W + 8, h, met->radius, C_SEL, ra);
            int ty = y + (h - font_h[F_LIST]) / 2, xr = x0 + W - (sel ? 4 : 0);
            text(x0 + (sel ? SEL_INDENT : 0), ty, ep_name[k], sel ? F_LISTB : F_LIST,
                 mix(C_BG, ink, ra));
            if (k == EP_CUSTOM)
            {
                text_right(xr, ty, ">", F_LIST, mix(C_BG, ink, ra));
                xr -= text_w(">", F_LIST) + 8;
            }
            if (k == on)
            {
                /* a check, two strokes */
                int cx = xr - 12, cyy = y + h / 2;
                unsigned c = sel ? C_ONSEL : acc;
                capsule(cx * 64, (cyy) * 64, (cx + 4) * 64, (cyy + 4) * 64, 77, c, ra);
                capsule((cx + 4) * 64, (cyy + 4) * 64, (cx + 11) * 64, (cyy - 5) * 64, 77, c, ra);
            }
        }
        y += h;
    }
}

/* Custom: five sliders, the one in focus the accent's */
static void draw_eq_custom(int dx, int alpha)
{
    unsigned long now = NOW_US();
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    bool round = met->radius;
    int top = HDR_Y + 36, bot = 196, mid = (top + bot) / 2, half = (bot - top) / 2;
    int tw = round ? 6 : 4;
    unsigned trk = mix(C_BG, C_FG, 31), soft = mix(C_BG, C_MUTED, 180);
    char s[32];

    text(x0, TITLE_Y, "Custom", F_TITLE, mix(C_BG, C_FG, alpha));
    int g = eq.g[eq.band];
    rb->snprintf(s, sizeof(s), "%s · %s%d dB", eq_hzs[eq.band], g > 0 ? "+" : "", g);
    text(x0, HDR_Y, s, F_SUB, mix(C_BG, C_MUTED, alpha));

    for (int x = 0; x < W; x += 5)
        fill_a(x0 + x, mid, 2, 1, trk, alpha);
    for (int i = 0; i < EQ_N; i++)
    {
        bool f = i == eq.band;
        unsigned col = f ? C_ACCENT : soft;
        int cx = x0 + W * (2 * i + 1) / (2 * EQ_N);
        int y = mid - tw_at(&eq.curve[i], now) * half / (EQ_MAXDB * 256);
        fill_r(cx - tw / 2, top, tw, bot - top, round ? tw / 2 : 0, trk, alpha);
        if (y != mid)
            fill_a(cx - tw / 2, MIN(y, mid), tw, MAX(y - mid, mid - y), col, alpha);
        if (round)
        {
            int d = f ? 16 : 12;
            fill_r(cx - d / 2, y - d / 2, d, d, d / 2, col, alpha);
        }
        else
        {
            int kw = f ? 28 : 22, kh = f ? 10 : 8;
            fill_a(cx - kw / 2, y - kh / 2, kw, kh, col, alpha);
        }
        text(cx - text_w(eq_lab[i], F_SUB) / 2, bot + 8, eq_lab[i], F_SUB,
             mix(C_BG, f ? C_FG : C_MUTED, alpha));
    }
}

static void draw_eq(int dx, int alpha)
{
    int p = tw_at(&eq.sub, NOW_US());
    if (p < 256)
        draw_eq_list(dx - 24 * p / 256, alpha * (256 - p) / 256);
    if (p > 0)
        draw_eq_custom(dx + 24 * (256 - p) / 256, alpha * p / 256);
}

/* ---------- full frame ---------- */

/* one node, between its state in the scene being left and the one being
   entered; alpha 0..256, st_* drive the staircase of an entering list */
static void draw_node_body(const struct node *a, const struct node *b, int p, int alpha,
                           int st_ms, int st_step)
{
    switch (NKIND(b->id))
    {
        case ND_TITLE:
        {
            if (a->title.home && b->title.home)
                break;          /* home draws its own labels */
            const char *pa, *na, *pb, *nb;
            title_of(a->title.d, &pa, &na);
            title_of(b->title.d, &pb, &nb);
            if (a->title.home || b->title.home)
            {
                /* the entry's label grows into its section's title, or back:
                   the same string in the two fonts, laid on each other, the
                   label's giving way early to the title's */
                int q = a->title.home ? p : 256 - p;    /* 256: the title end */
                int x8 = a->title.x * 256 + (b->title.x - a->title.x) * p;
                int y8 = a->title.y * 256 + (b->title.y - a->title.y) * p;
                text_morph(nb, F_HOME, F_TITLE, x8, y8, q, clampi(q * 3, 0, 256),
                           C_FG, alpha);
                break;
            }
            if (sets_morph)
            {
                /* into a settings category: "Settings" steps left and
                   dims, the category's label grows from its row into the
                   title right behind it */
                int q = b->title.d == 1 ? p : 256 - p;  /* 256: in the category */
                int tx = lerp(HOME_X, HOME_X - TITLE_STEP, q);
                text(tx, TITLE_Y, "Settings", F_TITLE,
                     mix(C_BG, mix(C_FG, C_MUTED, q), alpha));
                int lx, ly;
                sets_label_at(&lx, &ly);
                int ex = HOME_X - TITLE_STEP + text_w(SET_PRE, F_TITLE);
                int x8 = lx * 256 + (ex - lx) * q, y8 = ly * 256 + (TITLE_Y - ly) * q;
                text_morph(cols[0].items[cols[0].sel].name, F_LISTB, F_TITLE, x8, y8, q,
                           clampi(q * 3, 0, 256),
                           mix(C_ONSEL, C_FG, clampi(q * 2, 0, 256)), alpha);
                break;
            }
            /* the title slides 48 px per level, cross-fading when its
               text changes */
            int tx = lerp(a->title.x, b->title.x, p);
            if (!rb->strcmp(pa, pb) && !rb->strcmp(na, nb))
                draw_title(tx, b->title.d, alpha);
            else
            {
                int fo = clampi(256 - 2 * p, 0, 256), fi = clampi(2 * p - 256, 0, 256);
                if (fo) draw_title(tx, a->title.d, fo * alpha / 256);
                if (fi) draw_title(tx, b->title.d, fi * alpha / 256);
            }
            break;
        }
        case ND_HOME:
            draw_home(lerp(a->band.relx, b->band.relx, p), alpha, st_ms, st_step);
            break;
        case ND_HPANEL:
            draw_hpanel(lerp(a->band.relx, b->band.relx, p), alpha);
            break;
        case ND_HDR:
            draw_header(b->hdr.d, lerp(a->hdr.x, b->hdr.x, p),
                        lerp(a->hdr.y, b->hdr.y, p), alpha);
            break;
        case ND_LIST:
        {
            /* a column that slides out of the screen, or in from it, keeps
               the vertical geometry of the end where it is on view: the
               deeper level moves the header, and interpolating its layout
               would lift the column as it travels sideways */
            struct slotpos sa = a->list.s, sb = b->list.s;
            bool offa = sa.x + sa.w <= 0, offb = sb.x + sb.w <= 0;
            if (offa != offb)
            {
                const struct slotpos *v = offa ? &sb : &sa;
                sa.top = sb.top = v->top;
                sa.focus = sb.focus = v->focus;
                sa.anchor = sb.anchor = v->anchor;
                sa.fol = sb.fol = v->fol;
            }
            draw_column(&cols[b->list.col], &sa, &sb, p,
                        lerp(a->list.act, b->list.act, p), alpha, st_ms, st_step);
            break;
        }
        case ND_SHEET:
        {
            /* the Now Playing sheet sweeps up over the browser */
            int py = lerp(a->sheet.py, b->sheet.py, p);
            int op = clampi((LCD_HEIGHT - py) * 256 / (LCD_HEIGHT - SB_H), 0, 256);
            /* cubed: the shade clears far faster than the sheet uncovers, so
               what comes back into view is already at full brightness instead
               of crossing the screen as a grey band */
            op = op * op / 256 * op / 256;
            darken(SB_H, py, 32 - 16 * op / 256);
            fill(0, py, LCD_WIDTH, LCD_HEIGHT - py, C_BG);
            cur_py = py;
            break;
        }
        case ND_BART:
        case ND_ART:
        {
            /* a pair with one end on the browser and the other on the
               sheet is measured from where the sheet comes to rest:
               riding the sheet while it moves would make the cover
               chase a target and dip on its way */
            int base = a->rel && b->rel ? cur_py : SB_H;
            int ay = (a->rel ? base : 0) + a->rect.y;
            int by = (b->rel ? base : 0) + b->rect.y;
            /* in 1/256 px: a cover that flies or shrinks moves by fractions
               of a pixel, the scaler does not round it to whole ones */
            int x8 = a->rect.x * 256 + (b->rect.x - a->rect.x) * p;
            int y8 = ay * 256 + (by - ay) * p;
            int w8 = a->rect.w * 256 + (b->rect.w - a->rect.w) * p;
            int h8 = a->rect.h * 256 + (b->rect.h - a->rect.h) * p;
            /* the cover on its way out belongs to the sheet: the sheet
               wipes it from the top as it goes down. Carrying it down
               instead moves a solid block 25 px a frame, and the panel
               is still taking the frame before, so it shows the cover
               at several heights at once */
            int cut = a->id == NID(ND_ART, 1) ? cur_py : -LCD_HEIGHT;
            int dim = lerp(a->rect.dim, b->rect.dim, p);
            /* on home the cover stays on the panel, whatever its size */
            int xcut = lerp(a->rect.panel ? HPANEL_X : 0, b->rect.panel ? HPANEL_X : 0, p);
            if ((x8 >> 8) < LCD_WIDTH)
                draw_art(a, b, p, x8, y8, w8, h8, alpha * (256 - dim) / 256, xcut, cut);
            break;
        }
        case ND_NPMETA:
        case ND_NPPROG:
        case ND_NPCHIPS:
        {
            int base = a->rel && b->rel ? cur_py : SB_H;
            int ay = (a->rel ? base : 0) + a->band.rely;
            int by = (b->rel ? base : 0) + b->band.rely;
            int x = lerp(a->band.relx, b->band.relx, p), y = lerp(ay, by, p);
            if (NKIND(b->id) == ND_NPMETA)
                draw_np_meta(x, y, alpha);
            else if (NKIND(b->id) == ND_NPPROG)
                draw_np_prog(x, y, alpha);
            else
                draw_np_chips(x, y, alpha);
            break;
        }
        case ND_QS:
            draw_qs(lerp(a->band.rely, b->band.rely, p), alpha);
            break;
        case ND_VIEW:
            if (b->band.view == V_STORAGE)
                draw_storage(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_INFO)
                draw_info(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_KB)
                draw_kb(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_EQ)
                draw_eq(lerp(a->band.relx, b->band.relx, p), alpha);
            else
                draw_clock(lerp(a->band.relx, b->band.relx, p), alpha);
            break;
        case ND_QUEUE:
            draw_queue(lerp(a->rect.x, b->rect.x, p), cur_py);
            break;
        case ND_SB:
            draw_statusbar(lerp(a->sb.w, b->sb.w, p));
            break;
        case ND_STACK:
        {
            /* only in flight: at rest the rows draw their own covers */
            int k = b->id & 15;
            if (!(stack_pair >> k & 1))
                break;
            int x = lerp(a->stack.x, b->stack.x, p), y = lerp(a->stack.y, b->stack.y, p);
            /* shed early on the way out of the stack, put on late on the
               way into it */
            int lines = a->stack.lines == b->stack.lines ? b->stack.lines
                      : a->stack.lines > b->stack.lines ? 256 - clampi(2 * p, 0, 256)
                      : clampi(2 * p - 256, 0, 256);
            if (k)
                draw_stack_back(x, y, b->stack.key, b->stack.file, lines, alpha);
            else
                draw_stack_front(x, y, stack_pair & 2, b->stack.key, b->stack.file,
                                 lines, alpha);
            break;
        }
        default:
            break;
    }
}

/* the slowest node of the frame goes to the log: what a frame that came
   late spent its time on */
static void draw_node(const struct node *a, const struct node *b, int p, int alpha,
                      int st_ms, int st_step)
{
    unsigned long t0 = NOW_US();
    draw_node_body(a, b, p, alpha, st_ms, st_step);
    unsigned long dt = NOW_US() - t0;
    if (dt > node_worst_us)
    {
        node_worst_us = dt;
        node_worst_kind = NKIND(b->id);
    }
}

static void draw_frame(void)
{
    use_full();
    art_frame_begin();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);   /* clear_display skips in DRMODE_FG */
    cur_py = SB_H;
    us_art = 0;
    node_worst_us = 0;
    node_worst_kind = -1;
    text_max_us = text_sum_us = 0;
    n_b = scene_build(sc_b);
    {
        int ta = scene_find(sc_a, n_a, NID(ND_TITLE, 0));
        int tb = scene_find(sc_b, n_b, NID(ND_TITLE, 0));
        title_morph = tk_on && ta >= 0 && tb >= 0
                      && sc_a[ta].title.home != sc_b[tb].title.home;
        sets_morph = tk_on && ta >= 0 && tb >= 0 && section == H_SETTINGS
                     && !sc_a[ta].title.home && !sc_b[tb].title.home
                     && sc_a[ta].title.d + sc_b[tb].title.d == 1;
        stack_pair = 0;
        for (int k = 0; tk_on && k < 2; k++)
            if (scene_find(sc_a, n_a, NID(ND_STACK, k)) >= 0
                && scene_find(sc_b, n_b, NID(ND_STACK, k)) >= 0)
                stack_pair |= 1 << k;
    }

    scr_frame++;
    if (!tk_on)
    {
        for (int i = 0; i < n_b; i++)
            draw_node(&sc_b[i], &sc_b[i], 256, 256, 0, 0);
        scr_frame_end();
        return;
    }
    int ms = (int)((now_us - tk_t0) / 1000);
    /* kind by kind, so the drawing order holds across the two scenes:
       what leaves first, then what stays or arrives */
    for (int kind = 0; kind < ND_KINDS; kind++)
    {
        for (int i = 0; i < n_a; i++)
        {
            const struct node *a = &sc_a[i];
            if (NKIND(a->id) != kind || scene_find(sc_b, n_b, a->id) >= 0)
                continue;
            struct fx f = fx_for(a->id, FX_OUT, tkind);
            struct node out = *a;
            node_delta(&out, &f);
            int p = ease(clampi((ms - f.delay) * 256 / f.dur, 0, 256));
            draw_node(a, &out, p, f.fade ? 256 - p : 256,
                      ms - f.delay, -f.stagger);
        }
        for (int i = 0; i < n_b; i++)
        {
            const struct node *b = &sc_b[i];
            if (NKIND(b->id) != kind)
                continue;
            int j = scene_find(sc_a, n_a, b->id);
            struct fx f = fx_for(b->id, j >= 0 ? FX_PAIR : FX_IN, tkind);
            int p = ease(clampi((ms - f.delay) * 256 / f.dur, 0, 256));
            struct node in = j >= 0 ? sc_a[j] : *b;
            if (j < 0)
                node_delta(&in, &f);
            draw_node(&in, b, p, j < 0 && f.fade ? p : 256,
                      ms - f.delay, j < 0 ? f.stagger : 0);
        }
    }
}

/* ---------- navigation ---------- */
static void header_for(int d)
{
    struct column *c = &cols[d];
    char count[48];
    const char *noun = c->kind == K_ARTISTS ? "artists" : c->kind == K_ALBUMS ? "albums"
                     : c->kind == K_GENRES ? "genres" : "tracks";
    if (c->kind == K_ROOT)
    {
        struct tagcache_stat *st = rb->tagcache_get_stat();
        int w = db_progress();
        if (w != -1)
            rb->strlcpy(count, "Updating database", sizeof(count));
        else if (st && st->ready)
            rb->snprintf(count, sizeof(count), "%d tracks", st->total_entries);
        else
            rb->strlcpy(count, "Database not ready", sizeof(count));
        set_header(d, fonts_missing ? "Fonts missing: UI font" : "All music", "", count);
        hdrs[d].busy = w != -1;
        hdrs[d].wait = w;
        return;
    }
    if (c->kind == K_SETS)
    {
        set_header(d, "", "", "");
        return;
    }
    /* a menu: the row it is for, its detail or what its list is of */
    if (c->kind == K_MENU)
    {
        const struct column *up = &cols[d - 1];
        const struct item *it = &up->items[up->sel];
        char sb[96];
        const char *sub = row_sub(up, it, sb, sizeof(sb));
        if (!sub || !sub[0])
            sub = up->kind == K_TRACKS || up->kind == K_EPISODES || up->kind == K_PLTRACKS
                  ? hdrs[d - 1].ctx[0] : "";
        rb->strlcpy(count, sub, sizeof(count));
        set_header(d, it->name, count, "");
        return;
    }
    /* a category: its name is in the title */
    if (c->kind == K_PANEL)
    {
        set_header(d, titled(d) ? "" : cols[d - 1].items[cols[d - 1].sel].name, "", "");
        return;
    }
    if (c->kind == K_SOON)
    {
        set_header(d, titled(d) && section == H_SETTINGS ? "" : soon_ctx, "", soon_count);
        return;
    }
    if (c->kind == K_SHOWS || c->kind == K_EPISODES)
    {
        int unread = 0;
        for (int i = 0; i < c->count; i++)
            unread += c->kind == K_EPISODES && c->items[i].sort == EP_NEW;
        if (c->kind == K_SHOWS)
            rb->snprintf(count, sizeof(count), "%d unplayed", shows_unread);
        else if (unread)
            rb->snprintf(count, sizeof(count), "%d episodes, %d unplayed", c->count, unread);
        else
            rb->snprintf(count, sizeof(count), "%d episode%s", c->count, c->count == 1 ? "" : "s");
        set_header(d, c->kind == K_SHOWS ? "All shows" : cols[d - 1].items[cols[d - 1].sel].name,
                   "", count);
        return;
    }
    if (c->kind == K_BOOKS)
    {
        int prog = 0;
        for (int i = 0; i < c->count; i++)
            prog += c->items[i].sort == EP_PROG;
        if (prog)
            rb->snprintf(count, sizeof(count), "%d books, %d under way", c->count, prog);
        else
            rb->snprintf(count, sizeof(count), "%d book%s", c->count, c->count == 1 ? "" : "s");
        set_header(d, "All books", "", count);
        return;
    }
    if (c->kind == K_CHAPTERS)
    {
        int m = MIN(rb->snprintf(count, sizeof(count), "%d chapter%s \xc2\xb7 ", c->count,
                                 c->count == 1 ? "" : "s"), (int)sizeof(count) - 1);
        bool any = false, all = true;
        for (int i = 0; i < c->count; i++)
        {
            any |= c->items[i].sort != EP_NEW;
            all &= c->items[i].sort == EP_DONE;
        }
        left_str(count + m, sizeof(count) - m, all ? EP_DONE : any ? EP_PROG : EP_NEW,
                 book_left(c), true);
        set_header(d, c->title ? c->title : "", c->author ? c->author : "", count);
        return;
    }
    if (c->kind == K_PLAYLISTS && c->pick)
    {
        /* what is added, and to what */
        set_header(d, cols[d - 1].items[cols[d - 1].sel].name, "Add to Playlist", "");
        return;
    }
    if (c->kind == K_PLAYLISTS || c->kind == K_PLTRACKS)
    {
        const char *what = c->kind == K_PLAYLISTS ? "playlist" : "track";
        /* New Playlist is not one */
        int n = c->count - (c->kind == K_PLAYLISTS && c->count && c->items[0].sort == PL_NEW);
        rb->snprintf(count, sizeof(count), "%d %s%s", n, what, n == 1 ? "" : "s");
        set_header(d, c->kind == K_PLAYLISTS ? "All playlists"
                      : cols[d - 1].items[cols[d - 1].sel].name, "", count);
        return;
    }
    rb->snprintf(count, sizeof(count), "%d %s", c->count, noun);
    /* how the column was reached, or what it belongs to */
    const struct column *up = &cols[d - 1];
    if (up->kind == K_ROOT)
    {
        set_header(d, root_ctx[up->sel], "", count);
        return;
    }
    const struct item *it = &up->items[up->sel];
    const char *sub = "";       /* an album's tracks: its artist */
    if (c->kind == K_TRACKS && up->kind == K_ALBUMS)
    {
        const struct column *art = &cols[d - 2];
        if (it->sub)
            sub = it->sub;
        else if (art->kind == K_ARTISTS)
            sub = art->items[art->sel].name;
    }
    set_header(d, it->name, sub, count);
}

static void start_level(int to, const char *what)
{
    scene_capture();
    int from = depth;
    depth = to;
    go(to > from ? TK_IN : TK_OUT, what);
}

static void reset_column(struct column *n, int level)
{
    rb->memset(n, 0, sizeof(*n));
    n->ar = &arenas[level];
    n->open_row = 0;
    n->open_p = 256;
    n->close_row = -1;
}

/* the loop ends, for a core screen (leave_lang, the System panel row it
   opens) or after USB (usb_back) */
static bool quit, usb_back;
static bool charge_go;          /* turned off with power in: the charging screen */
static long charge_toast_at;    /* tick: power came in, the toast if no host takes it */
static int leave_lang;
static void core_open(int lang)
{
    leave_lang = lang;
    quit = true;
}

/* the volume limit, a custom setting in the core: an int one here, so it
   slides, worded in the volume overlay's percent; none at the top */
static const char *vlim_format(char *buf, size_t size, int v, const char *unit)
{
    (void)unit;
    if (v >= rb->sound_max(SOUND_VOLUME))
        return rb->str(LANG_OFF);
    rb->snprintf(buf, size, "%d%%", vol_pct(v));
    return buf;
}

/* a limit below the volume brings the volume down to it at once */
static void vlim_apply(int v)
{
    (void)v;
    rb->sound_set(SOUND_VOLUME, rb->global_status->volume);
}

static const struct settings_list *vlim_setting(void)
{
    static struct int_setting info = {
        .option_callback = vlim_apply, .formatter = vlim_format,
    };
    static struct settings_list s = {
        .flags = F_INT_SETTING | F_T_INT | F_NO_WRAP,
        .lang_id = LANG_VOLUME_LIMIT,
        .int_setting = &info,
    };
    info.step = 1;          /* the wheel's step on the volume too */
    info.min = rb->sound_min(SOUND_VOLUME);
    info.max = rb->sound_max(SOUND_VOLUME);
    s.setting = &rb->global_settings->volume_limit;
    return &s;
}

/* ---------- audio effects ---------- */
/* The analog volume makes up for the DSP's cuts ahead of its boosts
   (dsp_makeup): down at once, up once the audio already in the buffer, cut
   less, has played (1/4 s while an effect is being set, low latency), so
   neither change is heard louder for a moment */
static struct {
    int to;                 /* tenth dB, where it goes at at */
    unsigned long at;       /* 0: nothing pending */
} mk;

static void makeup_to(int cb)
{
    if (cb <= sound_get_dsp_boost())
    {
        mk.at = 0;
        sound_set_dsp_boost(cb);
    }
    else
    {
        mk.to = cb;
        mk.at = NOW_US() + 350000;
    }
}

static void makeup_step(bool now)
{
    if (mk.at && (now || TIME_AFTER(NOW_US(), mk.at)))
    {
        mk.at = 0;
        sound_set_dsp_boost(mk.to);
    }
}

/* The PCM buffer holds seconds already through the DSP: kept to 1/4 s
   while an effect is being set (the Equalizer, Audio Effects, the quick
   screen's), what is chosen is heard as it is chosen */
static void low_latency(bool on)
{
    static bool was;
    if (on != was)
    {
        was = on;
        rb->pcmbuf_set_low_latency(on);
    }
}

/* the settings of Audio Effects the core words or applies otherwise: an
   int one each here, with its own words and callback */
static const struct settings_list *own_int(struct settings_list *s, struct int_setting *i,
                                           int *v, int min, int max, int step,
                                           const char *(*fmt)(char *, size_t, int, const char *),
                                           void (*cb)(int))
{
    i->min = min;
    i->max = max;
    i->step = step;
    i->formatter = fmt;
    i->option_callback = cb;
    s->flags = F_INT_SETTING | F_T_INT;
    s->int_setting = i;
    s->setting = v;
    return s;
}

/* Stereo Width: 100 % is the record as it is */
static const char *sw_format(char *buf, size_t size, int v, const char *unit)
{
    (void)unit;
    if (v == 100)
        return "Normal";
    rb->snprintf(buf, size, "%d%%", v);
    return buf;
}
static void sw_apply(int v) { rb->sound_set(SOUND_STEREO_WIDTH, v); }

/* Bass Depth, the core's bass enhancement, in its four steps */
static const char *pct_off_format(char *buf, size_t size, int v, const char *unit)
{
    (void)unit;
    if (!v)
        return rb->str(LANG_OFF);
    rb->snprintf(buf, size, "%d%%", v);
    return buf;
}
static void pbe_set(int v)
{
    dsp_pbe_enable(v);
    makeup_to(dsp_makeup());
}

/* Volume Leveling: the compressor in three strengths, with a soft knee and
   its make-up gain, so quiet passages rise as loud ones come down;
   compressor settings set elsewhere are Custom */
enum { LV_OFF, LV_LIGHT, LV_MEDIUM, LV_STRONG, LV_CUSTOM };
static const char *const lv_name[] = { "Off", "Light", "Medium", "Strong", "Custom" };
static const signed char lv_threshold[] = { 0, -6, -12, -18 };   /* dB */
static const signed char lv_ratio[] = { 0, 0, 1, 2 };           /* 2:1, 4:1, 6:1 */
static int lv;

static int lv_current(void)
{
    const struct compressor_settings *c = &rb->global_settings->compressor_settings;
    if (!c->threshold)
        return LV_OFF;
    for (int l = LV_LIGHT; l <= LV_STRONG; l++)
        if (c->threshold == lv_threshold[l] && c->ratio == lv_ratio[l] && c->knee == 1
            && c->makeup_gain == 1 && c->attack_time == 5 && c->release_time == 500)
            return l;
    return LV_CUSTOM;
}

static const char *lv_format(char *buf, size_t size, int v, const char *unit)
{
    (void)buf; (void)size; (void)unit;
    return lv_name[clampi(v, 0, LV_CUSTOM)];
}

static void lv_set(int v)
{
    if (v > LV_STRONG)
        return;
    struct compressor_settings *c = &rb->global_settings->compressor_settings;
    c->threshold = lv_threshold[v];
    if (v)
    {
        c->ratio = lv_ratio[v];
        c->knee = 1;
        c->makeup_gain = 1;
        c->attack_time = 5;
        c->release_time = 500;
    }
    dsp_set_compressor(c);
}

/* Sound Check: ReplayGain, by album, by track when shuffled, kept from
   clipping; or off */
static bool sc;

static void sc_set(bool on)
{
    struct replaygain_settings *r = &rb->global_settings->replaygain_settings;
    r->type = on ? REPLAYGAIN_SHUFFLE : REPLAYGAIN_OFF;
    r->noclip = true;
    replaygain_update();
}

/* a row's setting: the core's, or one of those above */
static const struct settings_list *prow_setting(const struct prow *p)
{
    static struct settings_list ss[3];
    static struct int_setting si[3];
    struct user_settings *gs = rb->global_settings;
    if (p->off == offsetof(struct user_settings, volume_limit))
        return vlim_setting();
    if (p->off == offsetof(struct user_settings, stereo_width))
        return own_int(&ss[0], &si[0], &gs->stereo_width, 0, 250, 5, sw_format, sw_apply);
    if (p->off == offsetof(struct user_settings, pbe))
        return own_int(&ss[1], &si[1], &gs->pbe, 0, 100, 25, pct_off_format, pbe_set);
    if (p->off == offsetof(struct user_settings, compressor_settings.threshold))
    {
        lv = lv_current();
        return own_int(&ss[2], &si[2], &lv, LV_OFF, LV_STRONG, 1, lv_format, lv_set);
    }
    if (p->off == offsetof(struct user_settings, replaygain_settings.type))
    {
        static struct settings_list s;
        static struct bool_setting b = { sc_set, LANG_ON, LANG_OFF, NULL };
        sc = gs->replaygain_settings.type != REPLAYGAIN_OFF;
        s.flags = F_BOOL_SETTING | F_T_BOOL;
        s.bool_setting = &b;
        s.setting = &sc;
        return &s;
    }
    return rb->find_setting((char *)gs + p->off);
}

/* the wheel steps a value either way and stops at its ends (SELECT steps
   it to the next, the first after the last) */
static void setting_step(const struct settings_list *s, int dir)
{
    if (set_is(s, F_INT_SETTING))
        rb->panel_step_setting(s, dir);
    else if (set_is(s, F_CHOICE_SETTING))
    {
        int *v = s->setting;
        int n = clampi(*v + dir, 0, s->choice_setting->count - 1);
        if (n == *v)
            return;
        *v = n;
        if (s->choice_setting->option_callback)
            s->choice_setting->option_callback(n);
    }
}

/* auto's hours only with auto, a theme's colours only with that theme */
static bool prow_wanted(const struct prow *p)
{
    const struct user_settings *gs = rb->global_settings;
    if (p->kind != P_SETTING)
        return true;
    if (p->off == offsetof(struct user_settings, shell_dark_from)
        || p->off == offsetof(struct user_settings, shell_light_from))
        return gs->shell_appearance == 2;
    if (p->off == offsetof(struct user_settings, shell_accent))
        return gs->shell_theme == TH_PLAT;
    if (p->off == offsetof(struct user_settings, shell_affiche_cw))
        return gs->shell_theme == TH_AFFICHE;
    if (p->off == offsetof(struct user_settings, shell_ludique_cw))
        return gs->shell_theme == TH_LUDIQUE;
    return true;
}

/* a panel opens with its first row selected: a settings category's, or
   Audio Effects over Sound's */
static void panel_open(struct column *n, const struct prow *src, int nsrc, struct pstate *ps)
{
    n->kind = K_PANEL;
    n->ps = ps;
    ps->src = src;
    ps->nsrc = nsrc;
    if (src == general_rows)
    {
        sector_t size, free;
        volume_size(IF_MV(0,) &size, &free);
        info_size_kib = size;
        info_free_kib = free;
    }
    n->count = 0;
    for (int i = 0; i < nsrc && n->count < PROWS_MAX; i++)
        if (prow_wanted(&src[i]))
            ps->rows[n->count++] = src[i];
    n->items = ps->items;
    for (int i = 0; i < n->count; i++)
    {
        rb->memset(&ps->items[i], 0, sizeof(ps->items[i]));
        ps->items[i].name = prow_label(&ps->rows[i]);
        ps->set[i] = ps->rows[i].kind != P_SETTING ? NULL : prow_setting(&ps->rows[i]);
    }
    int s = 0;
    while (s < n->count - 1 && ps->rows[s].kind == P_HEADER)
        s++;
    n->sel = n->open_row = s;
    n->pos = s * 256;
}

/* ---------- played / unplayed ---------- */
static void tick(void);

static void ep_write(int idx, bool played)
{
    rb->tagcache_update_numeric(idx, tag_playcount, played);
    rb->tagcache_update_numeric(idx, tag_lastelapsed, 0);
    rb->tagcache_update_numeric(idx, tag_lastoffset, 0);
}

static void col_place(struct column *c, int s)
{
    c->sel = c->open_row = s;
    c->pos = s * 256;
    c->open_p = 256;
    c->close_row = -1;
}

/* a column of podcasts or books read again, its selection kept on its
   show, episode, book or chapter wherever that moved; failing that, on
   the same row */
static void load_keep(struct column *c)
{
    static char file[MAX_PATH];
    struct item *it = c->count ? &c->items[c->sel] : NULL;
    uint32_t key = it ? it->key : 0;
    int32_t seek = it ? it->seek : 0;
    bool ip = it && it->sort < 0;
    bool by_file = c->kind == K_EPISODES || c->kind == K_CHAPTERS;
    if (it && by_file)
        rb->strlcpy(file, it->file, sizeof(file));  /* the arena is rewritten */
    int s = c->sel;
    load_column(c);
    for (int i = 0; it && i < c->count; i++)
        if (by_file ? !rb->strcmp(c->items[i].file, file)
                      && (c->kind != K_CHAPTERS || c->items[i].seek == seek)
                    : c->items[i].key == key && (c->items[i].sort < 0) == ip)
        {
            s = i;
            break;
        }
    col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
}

/* the podcast columns read again */
static void pod_reload(void)
{
    struct column *c = &cols[depth];
    load_keep(c);
    if (depth > 0 && cols[depth - 1].kind == K_SHOWS)
    {
        load_keep(&cols[depth - 1]);
        header_for(depth - 1);
    }
    if (c->count)
        header_for(depth);
    else if (depth > 0 && np_open)
        depth--;                            /* under the sheet: no flight */
    else if (depth > 0)
        start_level(depth - 1, "back");     /* none left under way */
}

/* an episode's menu, Mark Played: played, or unplayed again. The playing
   one plays on; the core leaves it no resume point when it ends. */
static void ep_toggle(void)
{
    struct column *c = &cols[depth];
    if (c->kind != K_EPISODES || c->count == 0)
        return;
    struct item *it = &c->items[c->sel];
    bool played = it->sort != EP_DONE;
    int m = ep_mark_find(it->idx);
    if (m < 0)
        m = ep_nmarks++ % EP_MARKS;
    ep_marks[m].idx = it->idx;
    ep_marks[m].played = played;
    ep_write(it->idx, played);
    toast_show(TK_DONE, TI_KIND, played ? "Marked as played" : "Marked as unplayed", NULL);
    struct mp3entry *cur = playing_id3();
    if (cur && !rb->strcasecmp(db_rel(cur->path), db_rel(it->file)))
        rb->tagtree_mark_played(played ? it->idx : -1);
    tick();
    pod_reload();
    pod_scan();
}

/* an episode starting, ending or stopping changes what the podcast lists
   and home's panel say: they read the database again. Called while the
   screen is still; music coming and going leaves them be. True when the
   screen changed. */
static bool pod_watch(void)
{
    static char last[MAX_PATH];
    static bool was_ep, primed;     /* the start read them already */
    struct mp3entry *cur = playing_id3();
    const char *now = cur ? cur->path : "";
    if (primed && !rb->strcmp(now, last))
        return false;
    bool is_ep = cur && is_episode(now);
    bool hit = primed && (was_ep || is_ep);
    primed = true;
    was_ep = is_ep;
    rb->strlcpy(last, now, sizeof(last));
    if (!hit)
        return false;
    pod_scan();
    if (!home_on && section == H_PODCASTS
        && (cols[depth].kind == K_SHOWS || cols[depth].kind == K_EPISODES))
        pod_reload();
    return true;
}

/* the books' columns read again */
static void book_reload(void)
{
    load_keep(&cols[depth]);
    if (depth > 0 && cols[0].kind == K_BOOKS)
    {
        load_keep(&cols[0]);
        header_for(0);
    }
    header_for(depth);
}

/* a book's file starting, ending or stopping: bcol follows the book
   playing, and the books' lists read the database again. Called while
   the screen is still. True when the screen changed. */
static bool book_watch(void)
{
    static char last[MAX_PATH];
    static bool was, primed;
    struct mp3entry *cur = playing_id3();
    const char *now = cur ? cur->path : "";
    if (primed && !rb->strcmp(now, last))
        return false;
    bool is = cur && is_book_file(now);
    bool hit = primed && (was || is);
    primed = true;
    was = is;
    rb->strlcpy(last, now, sizeof(last));
    if (is)
    {
        char title[8];
        bcol_load(book_of(now, cur->album, title, sizeof(title)));
    }
    if (q_open && q_book)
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
    if (!hit)
        return false;
    book_scan();
    if (!home_on && section == H_BOOKS
        && (cols[depth].kind == K_BOOKS || cols[depth].kind == K_CHAPTERS))
        book_reload();
    return true;
}

/* between reads, the playing book's rows follow playback: its chapters'
   states, its time left. True when the screen changed. */
static bool book_live(void)
{
    struct mp3entry *cur = playing_id3();
    if (!cur || home_on || section != H_BOOKS || book_live_at(&bcol, cur) < 0)
        return false;
    struct column *c = &cols[depth];
    if (c->kind == K_CHAPTERS && c->show == bcol.show)
    {
        book_live_at(c, cur);
        header_for(depth);
        return true;
    }
    for (int i = 0; c->kind == K_BOOKS && i < c->count; i++)
        if (c->items[i].key == bcol.show)
        {
            c->items[i].len = clamp32(book_left(&bcol));
            c->items[i].sort = EP_PROG;
            return true;
        }
    return false;
}

/* the playing episode's row counts its minutes down, without reading the
   database: its second line moves to a buffer of its own. True when the
   screen changed. */
static bool pod_live(void)
{
    static char sub[96];
    struct column *c = &cols[depth];
    struct mp3entry *cur = playing_id3();
    if (!cur || home_on || section != H_PODCASTS || c->kind != K_EPISODES)
        return false;
    const char *path = db_rel(cur->path);
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        if (it->sort != EP_PROG || rb->strcasecmp(db_rel(it->file), path))
            continue;
        it->at = clamp32(cur->elapsed);
        int m = 0;
        const char *dot = rb->strstr(it->sub, "\xc2\xb7 ");     /* In Progress: whose */
        if (dot)
            m = MIN((int)(dot + 3 - it->sub), (int)sizeof(sub) - 1);
        char buf[96];
        rb->strlcpy(buf, it->sub, m + 1);
        rb->snprintf(buf + m, sizeof(buf) - m, "%ld min left",
                     (MAX(0, (long)cur->length - (long)cur->elapsed) + 59999) / 60000);
        if (!rb->strcmp(buf, it->sub))
            return true;        /* the bar moved */
        rb->strlcpy(sub, buf, sizeof(sub));
        it->sub = sub;
        it->sfit_w = -1;
        return true;
    }
    return false;
}

static void np_toggle(bool open);

/* the playlist made, its track idx plays from el ms (0: where the core
   resumes it) once the first frame of Now Playing opening is out */
static long play_el;
static void np_play(int idx, long el)
{
    play_pending = idx;
    play_el = el;
    art_rides = false;      /* the cover flies in, it does not ride */
    scene_capture();
    np_open = true;
    np_quick = false;
    seek_on = false;
    seek_hold = 0;
    q_open = false;
    qm_reset();
    vol_shown = false;
    go(TK_PLAY, "play");
}

/* chapter k of bcol's book, from where it was left when it is under
   way, else from its start. In the file playing that is a seek;
   otherwise the book becomes the playlist, Now Playing opening over the
   list when anim */
static void book_start(int k, bool anim)
{
    const struct item *it = &bcol.items[k];
    struct mp3entry *cur = playing_id3();
    bool in_file = it->seek >= 0;
    long el = (it->sort == EP_PROG ? it->at : 0) + (in_file ? it->seek : 0);
    if (in_file && cur && !rb->strcasecmp(db_rel(cur->path), db_rel(it->file)))
    {
        rb->audio_pre_ff_rewind();
        rb->audio_ff_rewind(el);
        if (anim)
            np_toggle(true);
        return;
    }
    if (rb->playlist_create(NULL, NULL) != 0)
    {
        play_failed(false);
        return;
    }
    for (int i = 0; i < (in_file ? 1 : bcol.count); i++)
        rb->playlist_insert_track(NULL, bcol.items[i].file, PLAYLIST_INSERT_LAST, false, false);
    rb->playlist_sync(NULL);
    if (in_file && !el)
        el = 1;     /* from its start, not where the core would resume it */
    if (anim)
        np_play(in_file ? 0 : k, el);
    else
        rb->playlist_start(in_file ? 0 : k, el, 0);
}

/* SELECT on a book: on with it. The chapter heard last when it is
   under way, else the one after it; from the start once all are
   heard. Playing already: Now Playing. */
static void book_resume(void)
{
    struct column *c = &cols[depth];
    const struct item *it = &c->items[c->sel];
    struct mp3entry *cur = playing_id3();
    if (bcol.show == it->key && book_live_at(&bcol, cur) >= 0)
    {
        np_toggle(true);
        return;
    }
    bcol_load(it->key);
    if (!bcol.count)
        return;
    int k = 0;
    if (bcol.items[0].seek >= 0)
    {
        while (k < bcol.count && bcol.items[k].sort != EP_PROG)
            k++;
    }
    else
    {
        int last = -1;
        for (int i = 0; i < bcol.count; i++)
            if (bcol.items[i].idx != INT32_MIN
                && (last < 0 || bcol.items[i].idx > bcol.items[last].idx))
                last = i;
        k = last < 0 ? 0 : bcol.items[last].sort == EP_PROG ? last : last + 1;
    }
    book_start(k < bcol.count ? k : 0, true);
}

/* what row k of an artists', genres' or albums' list stands for, as the
   filters of the list one level down; an album's under an artist, only
   that artist's */
static void cat_filters(const struct column *c, int k, struct column *n)
{
    n->filt_tag[0] = c->kind == K_ARTISTS ? tag_artist
                   : c->kind == K_GENRES ? tag_genre : tag_album;
    n->filt_seek[0] = c->items[k].seek;
    n->nfilt = 1;
    if (c->kind == K_ALBUMS && c->nfilt && c->filt_tag[0] == tag_artist)
    {
        n->filt_tag[1] = tag_artist;
        n->filt_seek[1] = c->filt_seek[0];
        n->nfilt = 2;
    }
}

/* a playlist's file, from its row: the name, a NUL, the extension */
static void pl_path(const struct item *it, char *buf, size_t n)
{
    const char *pd = pl_dir();
    rb->snprintf(buf, n, "%s%s%s.%s", pd, pd[rb->strlen(pd) - 1] == '/' ? "" : "/",
                 it->name, it->name + rb->strlen(it->name) + 1);
}

static void enter(void)
{
    struct column *c = &cols[depth];
    if (c->count == 0)
        return;
    if (c->kind == K_CHAPTERS)
    {
        bcol_copy(c);
        if (c->sel < bcol.count)
            book_start(c->sel, true);
        return;
    }
    if (c->kind == K_TRACKS || c->kind == K_EPISODES || c->kind == K_PLTRACKS)
    {
        /* play the list from here; a playlist is the file itself, loaded
           as the core loads it: its rows are its tracks */
        bool ok;
        if (c->kind == K_PLTRACKS)
        {
            static char dir[MAX_PATH];
            rb->strlcpy(dir, pl_file, sizeof(dir));
            char *sl = rb->strrchr(dir, '/');
            *sl = '\0';
            ok = rb->playlist_create(dir[0] ? dir : "/", sl + 1) != -1;
        }
        else if ((ok = rb->playlist_create(NULL, NULL) == 0))
        {
            for (int i = 0; i < c->count; i++)
                rb->playlist_insert_track(NULL, c->items[i].file, PLAYLIST_INSERT_LAST, false, false);
            rb->playlist_sync(NULL);
        }
        if (ok)
            np_play(c->sel, 0);
        else
            play_failed(c->kind == K_PLTRACKS);
        return;
    }
    if (c->kind == K_PLAYLISTS && c->items[c->sel].sort == PL_NEW)
    {
        pl_new_open();
        return;
    }
    if (c->kind == K_PLAYLISTS && c->pick)
    {
        pick_add(&c->items[c->sel]);
        return;
    }
    if (depth >= MAX_LEVELS - 1)
        return;
    struct item *it = &c->items[c->sel];
    struct column *n = &cols[depth + 1];
    reset_column(n, depth + 1);

    if (c->kind == K_SETS)
    {
        if (!pcats[c->sel].rows)
        {
            core_open(pcats[c->sel].lang);
            return;
        }
        panel_open(n, pcats[c->sel].rows, pcats[c->sel].n, &pst[0]);
        header_for(depth + 1);
        start_level(depth + 1, "enter");
        return;
    }
    if (c->kind == K_ROOT)
    {
        static const enum colkind next[] = { K_ARTISTS, K_ALBUMS, K_GENRES };
        n->kind = next[c->sel];
    }
    else if (c->kind == K_PLAYLISTS)
    {
        n->kind = K_PLTRACKS;
        pl_path(it, pl_file, sizeof(pl_file));
    }
    else if (c->kind == K_BOOKS)
    {
        n->kind = K_CHAPTERS;
        n->show = it->key;
        rb->strlcpy(pod_art_path, it->file, sizeof(pod_art_path));
    }
    else if (c->kind == K_SHOWS)
    {
        n->kind = K_EPISODES;
        n->show = it->sort < 0 ? 0 : it->key;
        if (it->file)
            rb->strlcpy(pod_art_path, it->file, sizeof(pod_art_path));
    }
    else if (c->kind == K_ARTISTS || c->kind == K_GENRES || c->kind == K_ALBUMS)
    {
        /* an artist's albums; a genre's or an album's tracks */
        n->kind = c->kind == K_ARTISTS ? K_ALBUMS : K_TRACKS;
        cat_filters(c, c->sel, n);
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

/* the wheel clicks on the piezo, like the hardware button does, unless
   Wheel Clicks is off */
static void tick(void)
{
#if defined(HAVE_HARDWARE_CLICK) && !defined(SIMULATOR)
    if (rb->global_settings->keyclick_hardware)
        rb->piezo_button_beep(false, false);
#endif
}

static void move_sel(struct column *c, int dir)
{
    int s = c->sel;
    do
        s += dir;
    while (s >= 0 && s < c->count && row_is_header(c, s));
    if (s < 0 || s >= c->count)
        return;
    if (c->sel != s)
    {
        if (!cur_sess)
            session_mark("scroll");
        tick();
    }
    select_row(c, s);
}

/* ---------- context menus: building, acting ---------- */
static void menu_reset(struct column *m, struct item *buf)
{
    rb->memset(m, 0, sizeof(*m));
    m->kind = K_MENU;
    m->items = buf;
    m->close_row = -1;
    m->open_p = 256;
}

static void menu_add(struct column *m, int act, const char *name)
{
    struct item *it = &m->items[m->count++];
    rb->memset(it, 0, sizeof(*it));
    it->name = name;
    it->sort = act;
}

/* the lists a long SELECT opens a menu on */
static bool menu_on(enum colkind k)
{
    return k == K_ARTISTS || k == K_ALBUMS || k == K_GENRES || k == K_TRACKS
           || k == K_PLTRACKS || k == K_PLAYLISTS || k == K_EPISODES || k == K_BOOKS;
}

/* Play Next and Queue add to what plays: there has to be something */
static bool can_queue(void)
{
    return rb->audio_status() & AUDIO_STATUS_PLAY;
}

static void menu_open(void)
{
    struct column *c = &cols[depth];
    if (!c->count || depth >= MAX_LEVELS - 1)
        return;
    const struct item *it = &c->items[c->sel];
    if (c->kind == K_PLAYLISTS && (it->sort == PL_NEW || c->pick))
        return;
    struct column *m = &cols[depth + 1];
    menu_reset(m, menu_items);
    m->ar = &arenas[depth + 1];
    if (c->kind == K_BOOKS)
    {
        menu_add(m, MA_CHAPTERS, "Chapters");
        menu_add(m, MA_FINISHED, it->sort == EP_DONE ? "Mark Unfinished" : "Mark Finished");
    }
    else
    {
        if (c->kind == K_EPISODES)
        {
            menu_add(m, MA_PLAYED, it->sort == EP_DONE ? "Mark Unplayed" : "Mark Played");
            if (can_queue())
                menu_add(m, MA_SEP, "");
        }
        if (can_queue())
        {
            menu_add(m, MA_NEXT, "Play Next");
            menu_add(m, MA_QUEUE, "Queue");
        }
        if (c->kind == K_PLAYLISTS)
        {
            if (m->count)
                menu_add(m, MA_SEP, "");
            menu_add(m, MA_RENAME, "Rename");
            if (c->count > 2)
                menu_add(m, MA_PLMOVE, "Move");     /* among two at least */
            menu_add(m, MA_DELETE, "Delete");
        }
        else if (c->kind == K_PLTRACKS)
        {
            if (m->count)
                menu_add(m, MA_SEP, "");
            if (c->count > 1)
                menu_add(m, MA_PLMOVE, "Move");
            menu_add(m, MA_PLREMOVE, "Remove from Playlist");
            menu_add(m, MA_ADDPL, "Add to Playlist");
        }
        else if (c->kind != K_EPISODES)
            menu_add(m, MA_ADDPL, "Add to Playlist");
        if (c->kind == K_TRACKS || c->kind == K_PLTRACKS)
            menu_add(m, MA_INFO, "Track Info");
        else if (c->kind == K_ALBUMS)
            menu_add(m, MA_INFO, "Album Info");
    }
    if (!m->count)
        return;         /* nothing playing, nothing to do with an artist */
    header_for(depth + 1);
    tick();
    start_level(depth + 1, "menu");
}

/* row k's tracks after the one playing (next), or after those added
   before; how many went in */
static int menu_enqueue(const struct column *c, int k, bool next)
{
    const struct item *it = &c->items[k];
    int pos = next ? PLAYLIST_INSERT_FIRST : PLAYLIST_INSERT;
    if (c->kind == K_PLAYLISTS)
    {
        static char path[MAX_PATH];
        pl_path(it, path, sizeof(path));
        return rb->playlist_insert_playlist(NULL, path, pos, false) >= 0;
    }
    if (c->kind == K_TRACKS || c->kind == K_PLTRACKS || c->kind == K_EPISODES)
        return it->file && rb->playlist_insert_track(NULL, it->file, pos, false, true) >= 0;
    /* an artist, an album, a genre: its tracks as its list orders them, in
       the arena of the level the menu holds */
    struct column t;
    rb->memset(&t, 0, sizeof(t));
    t.kind = K_TRACKS;
    t.ar = &arenas[depth];
    cat_filters(c, k, &t);
    if (!load_column(&t))
        return 0;
    int n = 0;
    for (int i = 0; i < t.count; i++)
        n += rb->playlist_insert_track(NULL, t.items[i].file, n ? PLAYLIST_INSERT : pos,
                                       false, false) >= 0;
    rb->playlist_sync(NULL);
    return n;
}

/* a book's files all played, or none: as for an episode, marks stand in
   until the database has taken the writes */
static void book_mark(const struct item *bk_it, bool done)
{
    struct tagcache_search tcs;
    if (!rb->tagcache_search(&tcs, tag_filename))
        return;
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!is_book_file(tcs_buf))
            continue;
        const char *alb = entry_tag(&tcs, tag_album, sub_buf, sizeof(sub_buf)) ? sub_buf : NULL;
        if (book_of(tcs_buf, alb, fn_buf, sizeof(fn_buf)) != bk_it->key)
            continue;
        int m = ep_mark_find(tcs.idx_id);
        if (m < 0)
            m = ep_nmarks++ % EP_MARKS;
        ep_marks[m].idx = tcs.idx_id;
        ep_marks[m].played = done;
        ep_write(tcs.idx_id, done);
    }
    rb->tagcache_search_finish(&tcs);
    toast_show(TK_DONE, TI_KIND, done ? "Marked as finished" : "Marked as unfinished", NULL);
}

static void menu_act(void)
{
    struct column *m = &cols[depth];
    struct column *c = &cols[depth - 1];
    int k = c->sel;
    switch (m->items[m->sel].sort)
    {
        case MA_NEXT:
        case MA_QUEUE:
        {
            bool next = m->items[m->sel].sort == MA_NEXT;
            if (menu_enqueue(c, k, next) > 0)
                toast_show(TK_DONE, TI_KIND, next ? "Playing next" : "Queued",
                           c->items[k].name);
            start_level(depth - 1, "back");
            break;
        }
        case MA_INFO:
            info_open(c, k);
            break;
        case MA_PLAYED:
            start_level(depth - 1, "back");
            ep_toggle();
            break;
        case MA_FINISHED:
        {
            bool done = c->items[k].sort != EP_DONE;
            start_level(depth - 1, "back");
            book_mark(&c->items[k], done);
            tick();
            book_reload();
            break;
        }
        case MA_ADDPL:
            pick_open();
            break;
        case MA_RENAME:
            pl_rename_open();
            break;
        case MA_PLMOVE:
            start_level(depth - 1, "back");
            pl_moving = true;
            pl_move_from = cols[depth].sel;
            tick();
            break;
        case MA_DELETE:
        case MA_PLREMOVE:
            /* what can't be undone is asked first: the menu turns into the
               question, on Cancel */
            menu_reset(m, menu_items);
            m->ar = &arenas[depth];
            menu_add(m, MA_CANCEL, "Cancel");
            if (c->kind == K_PLAYLISTS)
                menu_add(m, MA_DELETE_OK, "Delete Playlist");
            else
                menu_add(m, MA_PLREMOVE_OK, "Remove from Playlist");
            tick();
            break;
        case MA_CANCEL:
            start_level(depth - 1, "back");
            break;
        case MA_PLREMOVE_OK:
            pl_track_remove();
            break;
        case MA_DELETE_OK:
            pl_delete();
            break;
        case MA_CHAPTERS:
            /* the chapters take the menu's place: the flight starts from
               the menu on screen */
            scene_capture();
            cap_held = true;
            depth--;
            enter();
            cap_held = false;
            break;
    }
}

/* ---------- Up next's menu ---------- */
static bool rating_ok(void)
{
    struct mp3entry *id3 = playing_id3();
    return id3 && id3->tagcache_idx && rb->global_settings->runtimedb && tagcache_is_usable();
}

static void qm_show(bool open)
{
    qm_from = qm_p;
    qm_t0 = NOW_US();
    qm_open = open;
}

/* the menu of row k: the track playing is rated, the others removed or
   moved; the whole list reshuffled, playback paused after a track or
   an album */
static void qm_open_for(int k)
{
    qm_k = k;
    menu_reset(&qmcol, qm_items);
    if (k == rb->playlist_get_display_index() - 1)
    {
        if (rating_ok())
        {
            menu_add(&qmcol, MA_RATING, "Rating");
            menu_add(&qmcol, MA_SEP, "");
        }
    }
    else
    {
        menu_add(&qmcol, MA_REMOVE, "Remove");
        menu_add(&qmcol, MA_MOVE, "Move");
        menu_add(&qmcol, MA_SEP, "");
    }
    menu_add(&qmcol, MA_RESHUFFLE, "Reshuffle");
    menu_add(&qmcol, MA_SAVEPL, "Save as Playlist");
    menu_add(&qmcol, MA_PAUSE, "Pause After");
    tick();
    qm_show(true);
}

/* the queue read again, the menu gone at once: its rows changed under it */
static void qm_after(int sel)
{
    qm_reset();
    if (!queue_load(sel))
        queue_show(false);
}

static void qm_act(void)
{
    int idx = (q_first + qm_k) % MAX(q_amount, 1);
    switch (qm_items[qmcol.sel].sort)
    {
        case MA_REMOVE:
            playlist_delete(NULL, idx);
            tick();
            qm_after(MIN(qm_k, rb->playlist_amount() - 1));
            break;
        case MA_MOVE:
            qm_show(false);
            q_moving = true;
            q_move_from = qm_k;
            select_row(&qcol, qm_k);
            tick();
            break;
        case MA_SAVEPL:
            /* the menu stays under the keyboard, gone once saved */
            kb_open("Save as Playlist", pl_new_name(NULL), true, q_save_done);
            break;
        case MA_RESHUFFLE:
            playlist_randomise(NULL, *rb->current_tick, true);
            toast_show(TK_DONE, TI_KIND, "Up next reshuffled", NULL);
            tick();
            qm_after(-1);
            break;
        case MA_PAUSE:
            audio_set_pause_after((audio_get_pause_after() + 1) % PAUSE_AFTER_NUM_MODES);
            tick();
            break;
        case MA_RATING:
        {
            struct mp3entry *id3 = playing_id3();
            if (!rate_edit)
                rate_v = id3 ? clampi(id3->rating, 0, 10) : 0;
            else if (id3 && id3->tagcache_idx)
            {
                id3->rating = rate_v;
                rb->tagcache_update_numeric(id3->tagcache_idx - 1, tag_rating, rate_v);
            }
            rate_edit = !rate_edit;
            tick();
            break;
        }
    }
}

/* the lifted row goes down or up a place; the playlist only moves it
   where it is dropped */
static void q_move_by(int dir)
{
    int k = qcol.sel, nk = k + dir;
    if (nk < 0 || nk >= qcol.count)
        return;
    if (!qcol.items[k].name)
        queue_fill(&qcol, k);
    if (!qcol.items[nk].name)
        queue_fill(&qcol, nk);
    struct item t = qcol.items[k];
    qcol.items[k] = qcol.items[nk];
    qcol.items[nk] = t;
    tick();
    select_row(&qcol, nk);
}

static void q_drop(bool keep)
{
    int to = qcol.sel;
    q_moving = false;
    if (keep && to != q_move_from)
        playlist_move(NULL, (q_first + q_move_from) % q_amount, (q_first + to) % q_amount);
    tick();
    qm_after(keep ? to : q_move_from);
}

/* a switch flips, a value steps to the next, both applied and saved at
   once; a slider takes the wheel until the next press */
static void panel_select(void)
{
    struct column *c = &cols[depth];
    int k = c->sel;
    const struct prow *p = &c->ps->rows[k];
    const struct settings_list *s = c->ps->set[k];
    if (p->kind == P_PANEL)
    {
        if (depth >= MAX_LEVELS - 1)
            return;
        struct column *n = &cols[depth + 1];
        reset_column(n, depth + 1);
        panel_open(n, fx_rows, ARRAYLEN(fx_rows), &pst[1]);
        header_for(depth + 1);
        start_level(depth + 1, "enter");
        return;
    }
    if (p->kind == P_LINK && p->lang == LANG_TIME_MENU)
    {
        clk_enter();
        return;
    }
    if (p->kind == P_INFO && p->off == INFO_STORAGE)
    {
        stor_enter();
        return;
    }
    if (p->kind == P_LINK && p->lang == LANG_EQUALIZER)
    {
        eq_enter();
        return;
    }
    if (p->kind == P_LINK)
    {
        core_open(p->lang);
        return;
    }
    if (!s)
        return;
    if (row_slides(p, s))
    {
        editing = !editing;
        edit_from = edit_p;
        edit_t0 = NOW_US();
        if (!editing)
            rb->settings_save();
        session_end();
        session_mark(editing ? "edit open" : "edit close");
        return;
    }
    if (set_is(s, F_BOOL_SETTING))
    {
        bool *b = s->setting;
        *b = !*b;
        if (s->bool_setting->option_callback)
            s->bool_setting->option_callback(*b);
    }
    else
        rb->option_select_next_val(s, false, true);
    rb->settings_save();
    pal_apply();
    load_fonts();
    if (s->setting == &rb->global_settings->shell_appearance
        || s->setting == &rb->global_settings->shell_theme)
    {
        /* rows come and go below it: the row stays where it is */
        struct column keep = *c;
        panel_open(c, c->ps->src, c->ps->nsrc, c->ps);
        c->sel = keep.sel;
        c->pos = keep.pos;
        c->open_row = keep.open_row;
        c->open_p = keep.open_p;
        c->close_row = keep.close_row;
        c->close_p = keep.close_p;
    }
    session_mark("setting");
}

static void home_refresh(void);

static void np_toggle(bool open)
{
    if (np_open == open)
        return;
    /* the level underneath shows the cover: closing is the opening
       flight played backwards, with no sheet. Otherwise the sheet
       slides down and wipes the cover on its way. */
    bool fly = !open && !home_on && art_at(depth);
    art_rides = !open && !fly;
    /* the capture blends the transition under way: it comes before go() */
    scene_capture();
    if (fly)
    {
        /* no sheet on the way back: the cover flies alone */
        int s = scene_find(sc_a, n_a, NID(ND_SHEET, 0));
        if (s >= 0)
        {
            rb->memmove(&sc_a[s], &sc_a[s + 1], (n_a - s - 1) * sizeof(sc_a[0]));
            n_a--;
        }
        go(TK_UNPLAY, "np fly back");
    }
    np_open = open;
    np_quick = false;
    seek_on = false;
    seek_hold = 0;
    q_open = false;
    qm_reset();
    vol_shown = false;
    if (!fly)
        go(open ? TK_NP_OPEN : TK_NP_CLOSE, open ? "np open" : "np close");
    if (!open && home_on)
        home_refresh();     /* playback may have stopped meanwhile */
    if (!open)
        book_live();        /* a chapter may have been skipped to */
}

static void qs_toggle(bool open)
{
    if (qs_open == open)
        return;
    scene_capture();
    qs_open = open;
    if (open)
        qs_sel = qs_page = 0;
    go(open ? TK_QS_OPEN : TK_QS_CLOSE, open ? "qs open" : "qs close");
}

/* from Light and Sleep to Audio Effects, and back with MENU to the cell
   that opened it: the band grows or shrinks to its page */
static void qs_page_go(int page)
{
    scene_capture();
    qs_page = page;
    qs_sel = page ? 0 : qs_cells() - 1;
    go(TK_QS_OPEN, page ? "qs effects" : "qs back");
}

/* the quick screen's Equalizer: the view Sound's opens, over whatever was
   under the quick screen; it comes back to the quick screen as it closes */
static void qs_eq(void)
{
    if (view == V_EQ)
    {
        qs_toggle(false);       /* the view is under it already */
        return;
    }
    scene_capture();
    eq.from_qs = true;
    eq.np = np_open;
    eq.home = home_on;
    eq.view = view;
    qs_open = np_open = home_on = false;
    eq_open();
}

/* an effect being set: heard at once */
static bool effects_shown(void)
{
    if (view == V_EQ || (qs_open && qs_page))
        return true;
    const struct column *c = &cols[depth];
    return !np_open && !home_on && !view && c->kind == K_PANEL && c->ps == &pst[1];
}

/* ---------- home ---------- */
/* the track a resume would start, for its cover: loading the saved
   playlist does not start playback */
static uint32_t resume_crc = ~0u;
static void resume_find(void)
{
    struct system_status *gs = rb->global_status;
    if (gs->resume_index < 0)
    {
        resume_ok = false;
        return;
    }
    if (resume_ok && gs->resume_crc32 == resume_crc)
        return;
    unsigned long t0 = NOW_US();
    resume_ok = false;
    struct playlist_track_info info;
    if ((rb->playlist_amount() > 0 || rb->playlist_resume() != -1)
        && rb->playlist_get_track_info(NULL, gs->resume_index, &info) >= 0)
    {
        rb->strlcpy(resume_path, info.filename, sizeof(resume_path));
        resume_key = resume_show = 0;
        rb->memset(&resume_id3, 0, sizeof(resume_id3));
        int fd = rb->open(resume_path, O_RDONLY);
        if (fd >= 0)
        {
            if (rb->get_metadata(&resume_id3, fd, resume_path))
                track_cover(&resume_id3, &resume_key, &resume_show);
            rb->close(fd);
        }
        resume_crc = gs->resume_crc32;
        resume_ok = true;
    }
    home_us[2] = NOW_US() - t0;
}

/* the menu's rows: Now Playing while something plays, Resume when a
   playlist can be resumed, neither otherwise. The selection stays on its
   entry. */
static void home_refresh(void)
{
    int cur = hcol.count ? home_ent[hcol.sel] : H_NP;
    bool playing = playing_id3() != NULL;
    if (!playing)
        resume_find();
    int n = 0, s = 0;
    for (int e = 0; e < H_COUNT; e++)
    {
        if (e == H_NP && !playing && !resume_ok)
            continue;
        if (e == cur)
            s = n;
        home_ent[n] = e;
        home_items[n].name = e == H_NP && !playing ? "Resume" : home_names[e];
        n++;
    }
    hcol.kind = K_HOME;
    hcol.items = home_items;
    hcol.count = n;
    if (s != hcol.sel || !hcol.count)
    {
        hcol.sel = hcol.open_row = s;
        hcol.pos = s * 256;
        hcol.open_p = 256;
        hcol.close_row = -1;
    }
}

/* SELECT on home: Now Playing opens over it (a resume starts once the
   first frame is out); a section takes the screen, its title growing
   out of the entry */
static void home_select(void)
{
    int e = home_ent[hcol.sel];
    if (e == H_NP)
    {
        if (!playing_id3())
            resume_pending = resume_ok;
        np_toggle(true);
        return;
    }
    struct column *c = &cols[0];
    reset_column(c, 0);
    if (e == H_MUSIC)
    {
        c->kind = K_ROOT;
        c->items = root_items;
        c->count = ARRAYLEN(root_items);
    }
    else if (e == H_SETTINGS)
    {
        c->kind = K_SETS;
        c->items = pcat_items;
        c->count = NPCATS;
    }
    else if (e == H_PODCASTS)
    {
        c->kind = K_SHOWS;
        if (!load_column(c))
        {
            reset_column(c, 0);
            c->kind = K_SOON;
            soon_ctx = "No podcasts";
            soon_count = "Episodes go in /Podcasts";
        }
    }
    else if (e == H_PLAYLISTS)
    {
        c->kind = K_PLAYLISTS;
        if (load_column(c) && c->count > 1)
            col_place(c, 1);    /* the first playlist, New Playlist above it */
        else if (!c->count)
        {
            static char where[MAX_PATH + 16];
            rb->snprintf(where, sizeof(where), "Playlists go in %s", pl_dir());
            reset_column(c, 0);
            c->kind = K_SOON;
            soon_ctx = "No playlists";
            soon_count = where;
        }
    }
    else    /* H_BOOKS */
    {
        c->kind = K_BOOKS;
        if (!load_column(c))
        {
            /* files there that the database has not taken in yet */
            bool files = false;
            DIR *dir = rb->opendir("/Audiobooks");
            if (dir)
            {
                struct dirent *de;
                while (!files && (de = rb->readdir(dir)))
                    files = de->d_name[0] != '.';
                rb->closedir(dir);
            }
            reset_column(c, 0);
            c->kind = K_SOON;
            soon_ctx = files ? "Not in the database yet" : "No audiobooks";
            soon_count = files ? "It takes new files in after a restart"
                               : "Books go in /Audiobooks";
        }
    }
    scene_capture();
    section = e;
    home_on = false;
    depth = 0;
    header_for(0);
    go(TK_HOME_OPEN, "home open");
}

static void home_back(void)
{
    scene_capture();
    home_on = true;
    home_refresh();
    go(TK_HOME_BACK, "home back");
}

static void np_volume(int dir)
{
    int v = rb->global_status->volume + dir;
    v = clampi(v, rb->sound_min(SOUND_VOLUME),
               MIN(rb->sound_max(SOUND_VOLUME), rb->global_settings->volume_limit));
    rb->global_status->volume = v;
    rb->sound_set(SOUND_VOLUME, v);
    if (!vol_shown || vol_vis() == 0)
        session_mark("volume");
    vol_shown = true;
    vol_t0 = NOW_US();
}

static void light_by(int dir)
{
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    int v = clampi(rb->global_settings->brightness + 2 * dir,
                   MIN_BRIGHTNESS_SETTING, MAX_BRIGHTNESS_SETTING);
    rb->global_settings->brightness = v;
    rb->backlight_set_brightness(v);
#else
    (void)dir;
#endif
}

static void seek_start(void)
{
    struct mp3entry *id3 = playing_id3();
    if (!id3 || !id3->length)
        return;
    seek_on = true;
    seek_ms = id3->elapsed;
    seek_t0 = NOW_US();
    session_mark("seek");
}

static void seek_by(long ms)
{
    struct mp3entry *id3 = playing_id3();
    if (!id3)
    {
        seek_on = false;
        return;
    }
    seek_ms = MAX(0, MIN(seek_ms + ms, (long)id3->length - 1));
    seek_t0 = NOW_US();
}

/* Seeking follows the wheel's angle itself, read every frame (the wheel's
   events come four clicks at a time, and drop while a frame draws). A
   click, 1/96 of a turn, is worth a 400th of the track or chapter turned
   slowly (a quarter a turn, a quarter second at least), up to 8 times that
   turned two turns a second: the speed, smoothed over about 100 ms, sets
   the gain, which grows with its square so a slow turn stays precise. */
#ifdef HAVE_WHEEL_POSITION
#define SEEK_V_FULL 192     /* clicks a second at full gain: 2 turns */
static int seek_wpos = -1;
static unsigned long seek_wus;  /* when seek_wpos was read */
static int seek_v;              /* clicks a second, smoothed */
static void seek_wheel(void)
{
    unsigned long now = NOW_US();
    int w = seek_on ? rb->wheel_status() : -1;
    if (w < 0 || seek_wpos < 0)
        seek_v = 0;             /* touched again: from slow */
    else
    {
        int d = w - seek_wpos;
        if (d < -48) d += 96;
        else if (d > 48) d -= 96;
        long dt = (long)MAX(now - seek_wus, 1000ul);
        int v = (int)MIN((long)(d < 0 ? -d : d) * 1000000L / dt, 2000L);
        int k = (int)MIN(dt * 256 / (100000L + dt), 256L);
        seek_v += (v - seek_v) * k / 256;
        if (d)
        {
            struct mp3entry *id3 = playing_id3();
            const struct item *fc = file_chapter(id3, seek_ms);
            long span = fc ? fc->len : id3 ? (long)id3->length : 0;
            long step = MAX(250L, span / 400);
            long f = MIN((long)seek_v, (long)SEEK_V_FULL) * 256 / SEEK_V_FULL;
            long gain = 256 + 7 * (f * f / 256);            /* 1 to 8, in 256ths */
            seek_by(d * (step * gain / 256));
        }
    }
    seek_wpos = w;
    seek_wus = now;
}
#endif

/* PREV / NEXT held: the playhead winds every frame, by the time the frame
   took, at a speed that grows the longer it is held: a 40th of the track
   or chapter a second at first (8 s at least), four times that after 3 s,
   so a two-hour book takes about 12 s end to end and a song 8 */
#define T_WIND_RAMP 3000000ul   /* us to full speed */
static void seek_wind(void)
{
    if (!seek_on || !seek_hold)
        return;
    unsigned long now = NOW_US();
    struct mp3entry *id3 = playing_id3();
    const struct item *fc = file_chapter(id3, seek_ms);
    long span = fc ? fc->len : id3 ? (long)id3->length : 0;
    int ramp = (int)(MIN(now - seek_wind_t0, T_WIND_RAMP) / (T_WIND_RAMP / 256));
    long rate = MAX(8000L, span / 40);              /* ms a second */
    rate += 3 * (rate / 256) * ramp;
    long dt = (long)MIN((now - seek_wind_at) / 1000, 100ul);    /* ms, a stall's capped */
    long ms = rate * dt / 1000;
    if (ms)
    {
        seek_by(seek_hold * ms);
        seek_wind_at = now;
    }
}

static void seek_apply(void)
{
    if (seek_on && playing_id3())
    {
        rb->audio_pre_ff_rewind();
        rb->audio_ff_rewind(seek_ms);
    }
    seek_on = false;
    seek_hold = 0;
}

/* previous / next in a file of chapters: the chapter's start, or the one
   before it in its first seconds; the file's edges are the track's.
   False when the track skips. */
static bool chapter_skip(int dir)
{
    struct mp3entry *cur = playing_id3();
    long el = cur ? (long)cur->elapsed : 0;
    int k = chapter_at(&bcol, cur, el);
    if (k < 0 || bcol.items[k].seek < 0)
        return false;
    if (dir > 0)
    {
        if (++k >= bcol.count)
            return false;
    }
    else if (el - bcol.items[k].seek < SKIP_THRESH)
    {
        if (k == 0)
            return false;
        k--;
    }
    rb->audio_pre_ff_rewind();
    rb->audio_ff_rewind(bcol.items[k].seek);
    return true;
}

/* SELECT, tapped, in Now Playing */
static void np_select(void)
{
    if (q_open)
        queue_play();
    else if (np_quick)
    {
        if (np_chip < np_nchips())      /* the track may have changed */
            chip_step(np_chip);
        else
            np_chip = np_nchips() - 1;
    }
    else if (seek_on)
        seek_apply();
    else
        seek_start();
}

/* ---------- per-frame update ---------- */
static bool col_moving(const struct column *c)
{
    return c->pos != c->sel * 256 || c->open_p < 256 || c->close_row >= 0;
}

/* a column chases its target (exponential approach), and its selected row
   opens on its own clock */
static bool col_step(struct column *c, int k, int step)
{
    bool anim = col_moving(c);
    int target = c->sel * 256;
    if (c->pos != target)
    {
        int diff = target - c->pos;
        int s = diff * k / 256;
        if (s == 0) s = diff > 0 ? 1 : -1;
        if (diff > -4 && diff < 4) s = diff;
        c->pos += s;
    }
    if (c->open_p < 256)
        c->open_p = MIN(256, c->open_p + step);
    if (c->close_row >= 0)
    {
        c->close_p = MAX(0, c->close_p - step);
        if (c->close_p == 0) c->close_row = -1;
    }
    return anim;
}

static bool update(unsigned long now)
{
    static unsigned long last;
    int dt = last ? (int)((now - last) / 1000) : 16;
    last = now;
    bool anim = false;

    if (tk_on)
    {
        if ((int)((now - tk_t0) / 1000) >= tk_total[tkind])
            tk_on = false;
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
    if (seek_on && !seek_hold && now - seek_t0 > T_SEEK_IDLE * 1000ul)
        seek_apply();

    int k = clampi(dt * 256 / (SCROLL_TAU + dt), 1, 256);
    int step = clampi(dt * 256 / T_OPEN, 1, 256);
    for (int i = 0; i <= depth; i++)
        anim |= col_step(&cols[i], k, step);
    if (home_on)
        anim |= col_step(&hcol, k, step);
    if (q_open)
        anim |= col_step(&qcol, k, step);
    if (qm_p != (qm_open ? 256 : 0))
    {
        int t = clampi((int)((now - qm_t0) / 1000) * 256 / T_LEVEL, 0, 256);
        qm_p = lerp(qm_from, qm_open ? 256 : 0, t);
        anim = true;
    }
    if (qm_p)
        anim |= col_step(&qmcol, k, step);
    return anim;
}

/* ---------- input ---------- */

static void handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rep = b & BUTTON_REPEAT, rel = b & BUTTON_REL;
    bool np = np_open;

    if (kb.swallow && base == kb.swallow)
    {
        /* the rest of the hold that closed the keyboard, whatever else
           comes between; a new press is not */
        if (rel || rep)
        {
            if (rel)
                kb.swallow = 0;
            return;
        }
        kb.swallow = 0;
    }
    if (view == V_KB && kb_handle(b))
        return;
    if (pl_moving && pl_move_handle(b))
        return;
    if (view == V_CLOCK && !np && !qs_open && clk_handle(b))
        return;
    if (view == V_STORAGE && !np && !qs_open && stor_handle(b))
        return;
    if (view == V_EQ && !np && !qs_open && eq_handle(b))
        return;
    if (view == V_INFO && !np && !qs_open && info_handle(b))
        return;
    if (base == BUTTON_SCROLL_FWD || base == BUTTON_SCROLL_BACK)
    {
        if (rel)
            return;
        int dir = base == BUTTON_SCROLL_FWD ? 1 : -1;
        /* the wheel's own acceleration: notches this event is worth, more
           the faster it turns; 1 turned slowly */
        int fast = 1;
#ifdef HAVE_WHEEL_ACCELERATION
        fast = MAX(1, button_apply_acceleration(button_get_data()));
#endif
        if (qs_open)
        {
            if (qs_page)
            {
                if (qs_sel)
                {
                    setting_step(qs_fx_set(qs_sel), dir);
                    rb->settings_save();
                }
            }
            else if (qs_sel == 0) light_by(dir);
            else if (qs_sel == 1)
            {
                sleep_idx = clampi(sleep_idx + dir, 0, (int)ARRAYLEN(sleep_min) - 1);
                rb->set_sleeptimer_duration(sleep_min[sleep_idx]);
            }
        }
        else if (np && q_open && q_moving)
            q_move_by(dir);
        else if (np && q_open && rate_edit)
        {
            int v = clampi(rate_v + dir, 0, 10);
            if (v != rate_v)
                tick();
            rate_v = v;
        }
        else if (np && q_open && qm_open)
            move_sel(&qmcol, dir);
        else if (np && q_open)
            move_sel(&qcol, dir);
        else if (np && np_quick)
            np_chip = clampi(np_chip + dir, 0, np_nchips() - 1);
        else if (np && seek_on)
        {
#ifdef HAVE_WHEEL_POSITION
            if (rb->wheel_status() >= 0)
                return;     /* seek_wheel follows the turn itself */
#endif
            /* a hundredth of the track, or of the chapter of a file, a
               notch; turned fast, up to a tenth an event */
            struct mp3entry *id3 = playing_id3();
            const struct item *fc = file_chapter(id3, seek_ms);
            long span = fc ? fc->len : id3 ? (long)id3->length : 0;
            long step = MAX(1000L, span / 100);
            seek_by(dir * MIN(step * fast, MAX(step, span / 10)));
        }
        else if (np)
            np_volume(dir);
        else if (home_on)
            move_sel(&hcol, dir);
        else if (editing)
        {
            /* turned fast, a long slider (Battery Capacity) takes several
               steps a notch, up to a thirtieth of its range */
            const struct settings_list *s = cols[depth].ps->set[cols[depth].sel];
            int count = 1, val = 0;
            rb->get_setting_info_for_bar(s, 0, &count, &val);
            for (int i = MIN(fast, MAX(1, count / 30)); i > 0; i--)
                rb->panel_step_setting(s, dir);
            pal_apply();    /* auto's hours */
        }
        else
            move_sel(&cols[depth], dir);
        return;
    }

    switch (base)
    {
        case BUTTON_MENU:
            /* held, anywhere: the quick screen */
            if (rep && !menu_long)
            {
                menu_long = true;
                qs_toggle(!qs_open);
                break;
            }
            if (!rel)
                break;
            if (menu_long)
                menu_long = false;
            else if (qs_open && qs_page) qs_page_go(0);
            else if (qs_open) qs_toggle(false);
            else if (np)
            {
                if (q_open && q_moving) q_drop(false);
                else if (q_open && rate_edit) rate_edit = false;
                else if (q_open && qm_open) qm_show(false);
                else if (q_open) queue_show(false);
                else if (np_quick) np_quick = false;
                else if (seek_on) seek_on = false;      /* cancel: playback never moved */
                else np_toggle(false);
            }
            else if (editing) panel_select();
            else if (home_on) { if (playing_id3()) np_toggle(true); }
            else if (depth > 0) start_level(depth - 1, "back");
            else home_back();
            break;
        case BUTTON_SELECT:
            if (qs_open)
            {
                /* Light and Sleep take turns; Audio Effects opens; its
                   Equalizer opens its view, the rest step their value */
                if (!rel)
                    break;
                qs_sel = MIN(qs_sel, qs_cells() - 1);   /* playback may have stopped */
                if (!qs_page && qs_sel == 2) qs_page_go(1);
                else if (!qs_page) qs_sel ^= 1;
                else if (!qs_sel) qs_eq();
                else
                {
                    rb->option_select_next_val(qs_fx_set(qs_sel), false, true);
                    rb->settings_save();
                }
                break;
            }
            if (np && q_open && (qm_open || q_moving))
            {
                /* the menu's row acts, the lifted row drops, at once */
                if (rel)
                    sel_long = false;
                else if (!rep && !sel_long)
                {
                    if (q_moving) q_drop(true);
                    else qm_act();
                    sel_long = true;    /* the release belongs to this press */
                }
                break;
            }
            if (np)
            {
                /* tap: lookup (or the chip / queue row); hold: the chips,
                   on an Up next row its menu */
                if (rep && !sel_long)
                {
                    sel_long = true;
                    if (q_open && !q_book)
                        qm_open_for(qcol.sel);
                    else if (!q_open)
                    {
                        seek_on = false;
                        np_quick = !np_quick;
                        np_chip = 0;
                    }
                }
                else if (rel)
                {
                    if (!sel_long)
                        np_select();
                    sel_long = false;
                }
                break;
            }
            /* a row with a menu acts on release: held, its menu opens. A
               book goes on where it was left. */
            if (!home_on && menu_on(cols[depth].kind))
            {
                bool book = cols[depth].kind == K_BOOKS;
                if (!rel && !rep)
                    ep_press = true;
                else if (rep && ep_press && !sel_long)
                {
                    sel_long = true;
                    menu_open();
                }
                else if (rel)
                {
                    if (ep_press && !sel_long)
                    {
                        if (book) book_resume();
                        else enter();
                    }
                    ep_press = sel_long = false;
                }
                break;
            }
            if (rel)
                sel_long = ep_press = false;    /* a mark may have left the episodes */
            if (rel || rep)
                break;
            if (home_on)
                home_select();
            else if (cols[depth].kind == K_PANEL)
                panel_select();
            else if (cols[depth].kind == K_MENU)
                menu_act();
            else
                enter();
            if (np_open)
                sel_long = true;    /* the release belongs to this press */
            break;
        case BUTTON_PLAY:
            /* nothing loaded (after a restart, at a playlist's end): PLAY
               starts where playback stopped, as Home's Resume does, once
               the next frame is out */
            if (rep && !play_long)
            {
                play_long = true;
                if (!playing_id3() && !resume_pending)
                {
                    resume_find();
                    resume_pending = resume_ok;
                }
                if (!np) np_toggle(true);
                else if (playing_id3()) queue_show(!q_open);
            }
            else if (rel)
            {
                if (!play_long && (rb->audio_status() & AUDIO_STATUS_PLAY))
                {
                    if (rb->audio_status() & AUDIO_STATUS_PAUSE) rb->audio_resume();
                    else rb->audio_pause();
                }
                else if (!play_long && !resume_pending)
                {
                    resume_find();
                    resume_pending = resume_ok;
                }
                play_long = false;
            }
            break;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
        {
            if (qs_open)
            {
                if (rel)    /* round the cells, the last one next to the first */
                    qs_sel = (qs_sel + (base == BUTTON_RIGHT ? 1 : qs_cells() - 1))
                             % qs_cells();
                break;
            }
            /* tap: previous / next track; hold: wind, jumping on release */
            int dir = base == BUTTON_RIGHT ? 1 : -1;
            if (!np || q_open || !playing_id3())
                break;
            if (rep)
            {
                if (!seek_hold)
                {
                    seek_start();
                    if (!seek_on)
                        break;
                    seek_hold = dir;
                    seek_wind_t0 = seek_wind_at = NOW_US();
                }
                /* seek_wind moves it, every frame */
            }
            else if (rel)
            {
                if (seek_hold)
                    seek_apply();
                else
                {
                    seek_on = false;
                    if (!chapter_skip(dir))
                    {
                        if (dir > 0) rb->audio_next();
                        else rb->audio_prev();
                    }
                }
            }
            break;
        }
        default:
        {
            /* the USB screen runs in there, the disk away from the
               cache, and returns once unplugged */
            if (b == SYS_USB_CONNECTED)
            {
                art_exit();
                charge_toast_at = 0;    /* a host: the USB screen says it */
            }
            if (b == SYS_CHARGER_CONNECTED)
                charge_toast_at = *rb->current_tick + HZ;
            /* turned off while it charges: it stays up, on the charging
               screen; the core's power-off timer stopped */
            if (b == SYS_POWEROFF && rb->charger_inserted())
            {
                cancel_shutdown();
                charge_go = quit = true;
                break;
            }
#ifdef HAVE_HEADPHONE_DETECTION
            /* the core pauses what plays when they go */
            if (b == SYS_PHONE_UNPLUGGED
                && rb->audio_status() == AUDIO_STATUS_PLAY)
                toast_show(TK_INFO, TI_PHONES, "Headphones unplugged", "Playback paused");
#endif
            if (rb->default_event_handler(b) == SYS_USB_CONNECTED)
                usb_back = quit = true;
            break;
        }
    }
}

/* ---------- setup ---------- */
/* the theme's fonts, those of another one let go */
static void load_fonts(void)
{
    int t = clampi(rb->global_settings->shell_theme, 0, 2);
    if (t == font_theme)
        return;
    for (int i = 0; font_theme >= 0 && i < F_COUNT; i++)
        if (fonts[i] != FONT_UI)
            rb->font_unload(fonts[i]);
    font_theme = t;
    font_gen++;
    met = &theme_metrics[t];
    fonts_missing = false;
    for (int i = 0; i < F_COUNT; i++)
    {
        fonts[i] = rb->font_load(font_files[t][i]);
        if (fonts[i] < 0)
        {
            fonts[i] = FONT_UI;
            fonts_missing = true;
        }
        font_h[i] = rb->font_get(fonts[i])->height;
    }
}

/* ---------- home's numbers, read at start; the podcast panel again as
   episodes play and get marked ---------- */
static int count_unique(int tag)
{
    struct tagcache_search tcs;
    int n = 0;
    if (!rb->tagcache_search(&tcs, tag))
        return 0;
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
        if (tcs_buf[0] && tcs_buf[0] != '<')    /* not "<Untagged>" */
            n++;
    rb->tagcache_search_finish(&tcs);
    return n;
}

/* the podcast heard last */
static void pod_scan(void)
{
    struct tagcache_search tcs;
    struct mp3entry *cur = playing_id3();
    long best = -1, best_mt = -1;
    rb->memset(&pod, 0, sizeof(pod));
    if (!rb->tagcache_search(&tcs, tag_filename))
        return;
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!is_episode(tcs_buf))
            continue;
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        pod.unread += e.state == EP_NEW;
        pod.any = true;
        /* never heard anything: the newest episode stands in */
        if (e.last < best || (e.last == best && e.mtime <= best_mt))
            continue;
        best = e.last;
        best_mt = e.mtime;
        pod.in_prog = e.state == EP_PROG;
        pod.left_min = (int)((MAX(0, e.len - e.at) + 59999) / 60000);
        rb->strlcpy(pod.path, tcs_buf, sizeof(pod.path));
        if (!entry_tag(&tcs, tag_title, pod.ep, sizeof(pod.ep)))
            rb->strlcpy(pod.ep, rb->strrchr(pod.path, '/') + 1, sizeof(pod.ep));
        pod.key = ep_show(&tcs, pod.path, pod.show, sizeof(pod.show));
    }
    rb->tagcache_search_finish(&tcs);
}

/* the book heard last, its time left summed over its files */
static void book_scan(void)
{
    static uint32_t keys[BOOKS_MAX];
    struct tagcache_search tcs;
    struct mp3entry *cur = playing_id3();
    long best = 0;
    rb->memset(&bk, 0, sizeof(bk));
    if (!rb->tagcache_search(&tcs, tag_filename))
        return;
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!is_book_file(tcs_buf))
            continue;
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        const char *alb = entry_tag(&tcs, tag_album, sub_buf, sizeof(sub_buf)) ? sub_buf : NULL;
        uint32_t key = book_of(tcs_buf, alb, fn_buf, sizeof(fn_buf));
        int k = 0;
        while (k < bk.count && keys[k] != key)
            k++;
        if (k == bk.count && k < BOOKS_MAX)
            keys[bk.count++] = key;
        if (e.state == EP_NEW || e.last <= best)
            continue;
        best = e.last;
        bk.heard = true;
        bk.key = key;
        rb->strlcpy(bk.title, fn_buf, sizeof(bk.title));
        rb->strlcpy(bk.path, tcs_buf, sizeof(bk.path));
        if (!entry_tag(&tcs, tag_albumartist, bk.author, sizeof(bk.author))
            && !entry_tag(&tcs, tag_artist, bk.author, sizeof(bk.author)))
            bk.author[0] = '\0';
    }
    rb->tagcache_search_finish(&tcs);
    if (!bk.heard || !rb->tagcache_search(&tcs, tag_filename))
        return;
    /* its files' time left: the one heard last apart, for the countdown */
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!is_book_file(tcs_buf))
            continue;
        const char *alb = entry_tag(&tcs, tag_album, sub_buf, sizeof(sub_buf)) ? sub_buf : NULL;
        if (book_of(tcs_buf, alb, fn_buf, sizeof(fn_buf)) != bk.key)
            continue;
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        long left = e.state == EP_DONE ? 0 : e.state == EP_PROG ? MAX(0, e.len - e.at) : e.len;
        if (!rb->strcmp(tcs_buf, bk.path))
            bk.left_file = left;
        else
            bk.left_other += left;
    }
    rb->tagcache_search_finish(&tcs);
}

static void home_scan(void)
{
    unsigned long t0 = NOW_US();
    struct tagcache_stat *st = rb->tagcache_get_stat();
    if (st && st->ready)
    {
        lib_tracks = st->total_entries;
        lib_albums = count_unique(tag_album);
        lib_artists = count_unique(tag_artist);
    }
    unsigned long t1 = NOW_US();
    if (st && st->ready)
    {
        pod_scan();
        book_scan();
    }
    home_us[0] = t1 - t0;
    home_us[1] = NOW_US() - t1;

    n_playlists = pl_count();
}

/* ---------- in and out ---------- */
#define SHELL_MEM   (2u << 20)
static char shell_mem[SHELL_MEM] __attribute__((aligned(16)));

/* once: the memory shared out, the fonts loaded */
static void setup(void)
{
    rb = plugin_get_api();
    char *buf = shell_mem;
    size_t size = SHELL_MEM;
    art_carve(&buf, &size);
    /* level 1 holds the long lists (all artists / albums), level 0 the
       podcasts' shows, level 4 only a menu, which keeps nothing there, or
       Add to Playlist's playlists in its place; the queue gets an eighth */
    size_t share[MAX_LEVELS] = { size / 16, size * 9 / 32, size / 4, size / 4, size / 32 };
    for (int i = 0; i < MAX_LEVELS; i++)
    {
        arenas[i].base = buf;
        arenas[i].size = share[i] & ~(size_t)15;
        buf += arenas[i].size;
    }
    qarena.base = buf;
    qarena.size = (size / 8 - 64) & ~(size_t)15;

    load_fonts();
    ring_init();
    for (int i = 0; i < NPCATS; i++)
        pcat_items[i].name = (const char *)rb->str(pcats[i].lang);
    chip_set[0] = rb->find_setting(&rb->global_settings->playlist_shuffle);
    chip_set[1] = rb->find_setting(&rb->global_settings->repeat_mode);
    /* Sound Check keeps from clipping, settings saved before it too */
    if (rb->global_settings->replaygain_settings.type != REPLAYGAIN_OFF
        && !rb->global_settings->replaygain_settings.noclip)
        sc_set(true);
}

/* home, from an empty scene: its rows walk in the way they come back from
   a section. At the start, and after USB, the library maybe changed. */
static void open_home(void)
{
    depth = 0;
    np_open = q_open = qs_open = editing = pl_moving = false;
    qm_reset();
    edit_p = 0;
    reset_column(&cols[0], 0);
    reset_column(&hcol, 0);
    home_scan();
    home_on = true;
    home_refresh();
    n_a = 0;
    go(TK_HOME_BACK, "open");
}

/* the whole screen, drawn straight into */
static void screen_take(void)
{
    rb->viewport_set_defaults(&vp_full, SCREEN_MAIN);
    vp_full.x = vp_full.y = 0;
    vp_full.width = LCD_WIDTH;
    vp_full.height = LCD_HEIGHT;
    vp_full.font = FONT_UI;
    vp_clip = vp_full;
    rb->lcd_set_viewport(&vp_full);
    fb = vp_full.buffer->fb_ptr;
    fb_stride = vp_full.buffer->stride;
}

/* the screen taken from the theme, and the covers coming again */
static void show(void)
{
    pal_apply();
    rb->viewportmanager_theme_enable(SCREEN_MAIN, false, NULL);
    screen_take();
    art_start();
}

void shell_boot(void)
{
    rb = plugin_get_api();
    pal_apply();
    screen_take();
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    paint_mask(BOOT_LOGO_X, BOOT_LOGO_Y, BOOT_LOGO_W, BOOT_LOGO_H, boot_logo,
               C_ACCENT, 256);
    rb->lcd_update();
}

static void hide(void)
{
    toast_on = false;
    art_exit();
    rb->lcd_set_viewport(NULL);
    rb->viewportmanager_theme_undo(SCREEN_MAIN, true);
}

/* the battery: a warning at 10 %, again at 5 %; charging, or a level
   back over 15 %, starts over */
static int batt_warned = 100;
static bool batt_watch(void)
{
    int lvl = rb->battery_level();
    if (lvl < 0)
        return false;
    if (rb->charger_inserted() || lvl > 15)
    {
        batt_warned = 100;
        return false;
    }
    int step = lvl <= 5 ? 5 : lvl <= 10 ? 10 : 100;
    if (step >= batt_warned)
        return false;
    batt_warned = step;
    char d[48];
    rb->snprintf(d, sizeof(d), step == 5 ? "%d%% left · Connect to charge" : "%d%% left", lvl);
    toast_show(TK_WARN, TI_BATTERY, "Battery low", d);
    return true;
}

/* the database at work, ten times a second while Music's header shows
   it: its bar, and the header again once it starts or ends */
static unsigned long db_seen_us;
static bool db_watch(unsigned long now)
{
    if (home_on || now - db_seen_us < 100000)
        return false;
    db_seen_us = now;
    bool changed = false;
    for (int i = 0; i <= depth; i++)
    {
        if (cols[i].kind != K_ROOT)
            continue;
        int w = db_progress();
        if (hdrs[i].busy != (w != -1))
            header_for(i);
        else if (!hdrs[i].busy || (w == hdrs[i].wait && w != BAR_UNKNOWN))
            continue;
        hdrs[i].wait = w;
        changed = true;
    }
    return changed;
}

/* power in with no host to take the iPod over: a toast once it settles */
static bool charge_watch(void)
{
    if (!charge_toast_at || TIME_BEFORE(*rb->current_tick, charge_toast_at))
        return false;
    charge_toast_at = 0;
    int lvl = rb->battery_level();
    if (!rb->charger_inserted() || lvl < 0)
        return false;
    char d[8];
    rb->snprintf(d, sizeof(d), "%d%%", lvl);
    toast_show(TK_INFO, TI_CHARGING, "Charging", d);
    return true;
}

static bool upd_dirty;      /* the restart prompt was answered Later */

static void run(void)
{
    bool dirty = true;
    unsigned long np_drawn = 0;     /* Now Playing's last frame */
    unsigned long art_seen = 0;
    long last_min = -1;
    long live_due = *rb->current_tick + 10 * HZ;   /* the podcast rows' minutes */
    unsigned long t_end = NOW_US();     /* end of the previous loop's work */
    bool ui_up = false;
    live = true;
    while (!quit)
    {
        bool anim = tk_on || vol_shown || edit_p != (editing ? 256 : 0) || clk_moving()
                    || stor_busy() || eq_moving() || seek_on || mk.at
                    || (q_open && col_moving(&qcol)) || qm_p != (qm_open ? 256 : 0)
                    || (qm_p && col_moving(&qmcol)) || art_fading()
                    || toast_moving(NOW_US());
        for (int i = 0; i <= depth; i++)
            anim |= col_moving(&cols[i]);
        if (home_on)
            anim |= col_moving(&hcol);
        boost(&ui_up, anim);
        if (!anim)
            session_end();      /* idle: the next movement is a new animation */
        /* while the art loader works, look for what it brings in often */
        long tmo = art_idle ? HZ / 2 : HZ / 25;
        if (view == V_KB && kb.touched)
            tmo = 1;            /* the thumb on the wheel: follow it closely */
        if (toast_on && !anim)  /* up again when it starts fading out */
            tmo = clampi(toast_due(NOW_US()) * HZ / 1000 + 1, 1, tmo);
        long scr_ms = scr_next(NOW_US());
        if (scr_ms >= 0 && !anim)   /* the scrolling text's next step */
            tmo = clampi(scr_ms * HZ / 1000 + 1, 1, tmo);
        long b = anim ? rb->button_get(false) : rb->button_get_w_tmo(tmo);
        unsigned long t_in = NOW_US();
        while (b != BUTTON_NONE)
        {
            handle(b);
            dirty = true;
            b = rb->button_get(false);
        }
        if (quit)
            break;
        if (stor.depth >= 0)
        {
            stor_step(8000);
            dirty |= stor.depth < 0;    /* the walk ended */
        }
        dirty |= upd_dirty;
        upd_dirty = false;
        makeup_step(false);
        low_latency(effects_shown());
#ifdef HAVE_WHEEL_POSITION
        seek_wheel();
        dirty |= kb_wheel();
#endif
        seek_wind();
        bool kb_held = kb_step();
        if (!anim && !tk_on)
        {
            if (pod_watch())
                dirty = true;
            if (book_watch())
                dirty = true;
            if (TIME_AFTER(*rb->current_tick, live_due))
            {
                live_due = *rb->current_tick + 10 * HZ;
                dirty |= pod_live();
                dirty |= book_live();
            }
            dirty |= batt_watch();
            dirty |= db_watch(NOW_US());
            dirty |= charge_watch();
        }
        dirty |= wait_shown;    /* a wait left over the frame goes */
        wait_shown = false;

        unsigned long t_up = NOW_US();
        now_us = t_up;
        /* the screen moving holds the decodes back, a cover fading in does not */
        bool moving = update(t_up);
        if (moving || tk_on)
            ui_move_us = t_up;
        anim = moving || art_fading() || toast_moving(t_up) || clk_moving() || eq_moving()
               || seek_on       /* the playhead follows the wheel or a held key */
               || kb_held       /* a held button fills its mark */
               || (view == V_STORAGE && stor.known
                   && t_up - stor.known_t0 < T_STOR_FADE * 1000ul);
        if (art_arrival != art_seen)
        {
            art_seen = art_arrival;
            /* a fade of its own, not the tail of what the user started */
            if (!cur_sess && !rb->strcmp(pending_what, "idle"))
                session_mark("cover in");
            anim = true;
        }
        /* up before this frame: a cover that just came in starts a fade
           the top of the loop did not know about */
        if (anim)
            boost(&ui_up, true);
        unsigned long t_clk = NOW_US();
        struct tm *tm = rb->get_time();
        if (tm && tm->tm_min != last_min)
        {
            last_min = tm->tm_min;
            pal_apply();    /* auto turning */
            dirty = true;
        }
        if (np_open && !tk_on && t_up - np_drawn >= 250000)
            dirty = true;       /* elapsed time moves */
        /* the scrolling text steps on its own, but not under a toast */
        scr_ms = scr_next(t_up);
        if (scr_ms == 0 && toast_on)
            dirty = true;

        unsigned long t0 = NOW_US();
        seg_cur.outside = t_in - t_end;
        seg_cur.input = t_up - t_in;
        seg_cur.update = t_clk - t_up;
        seg_cur.clock = t0 - t_clk;
        if (anim || dirty)
        {
            draw_frame();
            toast_frame(NOW_US());
            unsigned long t1 = NOW_US();
            rb->lcd_update();
            unsigned long t2 = NOW_US();
            if (play_pending >= 0)
            {
                /* the browser is off screen before the disk and the audio
                   DMA start competing with lcd_update for the bus */
                rb->playlist_start(play_pending, play_el, 0);
                play_pending = -1;
            }
            if (resume_pending)
            {
                struct system_status *gs = rb->global_status;
                rb->playlist_resume_track(gs->resume_index, gs->resume_crc32,
                                          gs->resume_elapsed, gs->resume_offset);
                resume_pending = false;
                if (home_on && !np_open)
                    home_refresh();     /* Resume is Now Playing now */
            }
            if (anim)
                session_frame(t0, t1 - t0);
            else
                session_end();
            seg_prev.draw = t1 - t0;
            seg_prev.lcd = t2 - t1;
            art_prev = us_art;
            dec_prev = art_decoding;
            dirty = false;
            if (np_open && !tk_on)
                np_drawn = t0;
            scr_ms = scr_next(NOW_US());
            if (np_open && !tk_on && !anim)
                rb->sleep(scr_ms >= 0 && scr_ms < 250 ? scr_ms * HZ / 1000 + 1 : HZ / 4);
            else
                rb->yield();    /* threads are cooperative: let playback run */
        }
        else
        {
            session_end();
            seg_prev.draw = seg_prev.lcd = 0;
            if (scr_ms == 0)
                scr_step(t0);
        }
        t_end = NOW_US();
    }
    session_end();
    boost(&ui_up, false);
    low_latency(false);
    makeup_step(true);
    live = false;
}

/* ---------- the USB screen, drawn for the core's (usb_screen.c) ---------- */
/* Two states, each three parts that rise into place while fading in, one
   after the other: connected (title, subtitle, the dock connector), and
   the host done with the disk (a tick drawn into its ring, title,
   subtitle). One state goes to the other by playing its way in
   backwards. */
#define USB_RISE    40      /* px each part rises as it fades in */
#define T_USB_RISE  420     /* ms, each part */
#define T_USB_STATE (200 + T_USB_RISE)  /* ms, a state's way in */
#define USB_ART_X   78
#define T_TICK_RING 420     /* ms, the ring draws itself, from the part's start */
#define T_TICK_IN   300     /* ms, then the stroke, from the part's start */
#define T_TICK_DRAW 260
enum { USB_IN, USB_STOPPED, USB_NONE };
enum { UP_TITLE, UP_SUB, UP_DOCK, UP_TICK };
static const struct usbpart { char what; short y, delay; const char *s; }
usb_parts[2][3] = {
    {   /* the title at the mock-up's baseline */
        { UP_TITLE, 40, 0, "USB connected" },
        { UP_SUB, 73, 70, "Eject before disconnecting" },
        { UP_DOCK, 110, 200, NULL },
    },
    {
        { UP_TICK, 0, 0, NULL },
        { UP_TITLE, 140, 130, "Disconnected" },
        { UP_SUB, 173, 200, "You can unplug safely" },
    },
};
static bool ready, usb_up;
static int usb_min, usb_lvl, usb_font = -1, usb_state = USB_NONE;

static void usb_bar(void)
{
    struct tm *tm = rb->get_time();
    usb_min = tm ? tm->tm_min : -1;
    usb_lvl = rb->battery_level();
    draw_statusbar(LCD_WIDTH);
}

/* the dock connector is a coverage mask (white: none, black: full),
   painted in the accent: it follows the theme with nothing made for it.
   vis 0..256 fades it in. */
static void usb_art(int y, int vis)
{
    /* mixed per channel at 8 bits, not blend_at's 5: its rounding turns
       the light tints grey */
    const fb_data *m = (const fb_data *)usb_dock;
    for (int j = 0; j < BMPHEIGHT_usb_dock; j++, m += BMPWIDTH_usb_dock)
    {
        if (y + j >= LCD_HEIGHT)
            break;
        fb_data *d = fb + (y + j) * fb_stride + USB_ART_X;
        for (int i = 0; i < BMPWIDTH_usb_dock; i++)
        {
            int g = 63 - ((m[i] >> 5) & 63);    /* green: the finest channel */
            if (g)
                d[i] = mix(d[i], C_LINE, (g * 256 / 63) * vis >> 8);
        }
    }
}

/* The tick, the mock-up's: a ring 3 px wide, and a stroke 4 px wide over
   it, out of it at the top right. Its pixels are computed once, in 1/64
   px, each with its coverage and how far along its line it lies (the
   ring's angle clockwise from 12 o'clock, the stroke's length), for it to
   draw itself. */
#define Q6(v)   ((int)((v) * 64 + 0.5))
#define TICK_CX Q6(159.5)
#define TICK_CY Q6(88.5)
struct tickpx { short x, y, u; unsigned char cov, ring; };
static struct tickpx tickpx[1600];
static int ntick, tick_len;

static int isqrt(unsigned v)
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

/* the share of a pixel inside an edge it is e (1/64 px) within, 0..64 */
static int cov64(int e) { return clampi(e + 32, 0, 64); }

static void tick_init(void)
{
    static const int px[3] = { Q6(150.10), Q6(160.83), Q6(193.11) };
    static const int py[3] = { Q6(85.69), Q6(99.51), Q6(66.42) };
    int len[2];
    for (int k = 0; k < 2; k++)
    {
        int dx = px[k + 1] - px[k], dy = py[k + 1] - py[k];
        len[k] = isqrt(dx * dx + dy * dy);
    }
    tick_len = len[0] + len[1];
    for (int y = 54; y < 124; y++)
        for (int x = 125; x < 198; x++)
        {
            int cx = x * 64 + 32, cy = y * 64 + 32;
            int dx = cx - TICK_CX, dy = cy - TICK_CY;
            int d = isqrt(dx * dx + dy * dy);
            int c = MIN(cov64(Q6(31.5) - d), cov64(d - Q6(28.5)));
            if (c && ntick < (int)ARRAYLEN(tickpx))
                tickpx[ntick++] = (struct tickpx){ x, y, angle_cw(dx, dy),
                                                 c * 255 / 64, 1 };
            /* the stroke's two segments, square ends, the corner round */
            int best = 0, bu = 0;
            for (int k = 0; k < 2; k++)
            {
                int vx = px[k + 1] - px[k], vy = py[k + 1] - py[k];
                int wx = cx - px[k], wy = cy - py[k];
                int s = (wx * vx + wy * vy) / len[k];       /* along */
                int n = (wx * vy - wy * vx) / len[k];       /* across */
                int cc = cov64(Q6(2) - (n < 0 ? -n : n))
                         * MIN(cov64(s), cov64(len[k] - s)) / 64;
                if (cc > best)
                {
                    best = cc;
                    bu = (k ? len[0] : 0) + clampi(s, 0, len[k]);
                }
            }
            int jx = cx - px[1], jy = cy - py[1];
            int cj = cov64(Q6(2) - isqrt(jx * jx + jy * jy));
            if (cj > best)
            {
                best = cj;
                bu = len[0];
            }
            if (best && ntick < (int)ARRAYLEN(tickpx))
                tickpx[ntick++] = (struct tickpx){ x, y, bu, best * 255 / 64, 0 };
        }
}

/* the tick dy px low, vis 0..256 faded in, its ring and stroke drawn
   0..256 of their way */
static void usb_tick(int dy, int vis, int ring, int stroke)
{
    int rl = ring * (1024 + 8) / 256, sl = stroke * (tick_len + 64) / 256;
    for (int i = 0; i < ntick; i++)
    {
        const struct tickpx *p = &tickpx[i];
        int y = p->y + dy;
        if (y >= LCD_HEIGHT)
            continue;
        /* the drawn end softened over 1 px; the mock-up's opacities, the
           ring 50 %, the stroke 75 % */
        int f = p->ring ? clampi((rl - p->u) * 32, 0, 256)
                        : clampi((sl - p->u) * 4, 0, 256);
        if (!f)
            continue;
        int a = ((p->cov * (p->ring ? 128 : 192) >> 8) * f >> 8) * vis >> 8;
        fb_data *d = fb + y * fb_stride + p->x;
        *d = mix(*d, C_LINE, a);
    }
}

/* a state t ms into its way in */
static void usb_frame(int state, long t)
{
    fill(0, SB_H, LCD_WIDTH, LCD_HEIGHT - SB_H, C_BG);
    for (int i = 0; i < 3; i++)
    {
        const struct usbpart *pt = &usb_parts[state][i];
        long e = t - pt->delay;
        if (e <= 0)
            continue;
        int p = ease(MIN(256, (int)(e * 256 / T_USB_RISE)));
        int dy = USB_RISE * (256 - p) / 256;
        switch (pt->what)
        {
            case UP_TITLE:
            {
                /* the title's size is this screen's only */
                int tf = usb_font >= 0 ? usb_font : fonts[F_TITLE], w;
                rb->font_getstringsize((const unsigned char *)pt->s, &w, NULL, tf);
                rb->lcd_setfont(tf);
                rb->lcd_set_foreground(mix(C_BG, C_FG, p));
                rb->lcd_putsxy((LCD_WIDTH - w) / 2, pt->y + dy,
                               (const unsigned char *)pt->s);
                break;
            }
            case UP_SUB:
                text((LCD_WIDTH - text_w(pt->s, F_SUB)) / 2, pt->y + dy, pt->s,
                     F_SUB, mix(C_BG, C_MUTED, p));
                break;
            case UP_DOCK:
                usb_art(pt->y + dy, p);
                break;
            case UP_TICK:
                usb_tick(dy, p, ease(MIN(256, (int)(e * 256 / T_TICK_RING))),
                         e <= T_TICK_IN ? 0 :
                         ease(MIN(256, (int)((e - T_TICK_IN) * 256 / T_TICK_DRAW))));
                break;
        }
    }
}

/* from the state shown to another: the first's way in backwards, then
   the other's */
static void usb_play(int to)
{
    long back = usb_state == USB_NONE ? 0 : T_USB_STATE, t;
    boost(&usb_up, true);
    unsigned long t0 = NOW_US();
    do
    {
        t = (NOW_US() - t0) / 1000;
        if (t < back)
            usb_frame(usb_state, back - t);
        else
            usb_frame(to, MIN(t - back, T_USB_STATE));
        rb->lcd_update_rect(0, SB_H, LCD_WIDTH, LCD_HEIGHT - SB_H);
        rb->yield();
    } while (t < back + T_USB_STATE);
    boost(&usb_up, false);
    usb_state = to;
}

bool shell_usb_begin(void)
{
    if (!ready)
        return false;
    rb->viewportmanager_theme_enable(SCREEN_MAIN, false, NULL);
    rb->lcd_set_viewport(&vp_full);
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    usb_bar();
    usb_font = rb->font_load(big_font_files[font_theme]);
    if (!ntick)
        tick_init();
    /* every glyph drawn once, cached while the font files are still
       there: once the disk is the host's, only the cache is left */
    usb_frame(USB_IN, T_USB_STATE);
    usb_frame(USB_STOPPED, T_USB_STATE);
    text_w("0123456789:%", F_CAP);
    fill(0, SB_H, LCD_WIDTH, LCD_HEIGHT - SB_H, C_BG);
    rb->lcd_update();
    rb->backlight_on();
    return true;
}

void shell_usb_show(void)
{
    usb_play(USB_IN);
}

void shell_usb_stopped(bool stopped)
{
    int to = stopped ? USB_STOPPED : USB_IN;
    if (to == usb_state)
        return;
    rb->backlight_on();
    usb_play(to);
}

void shell_usb_end(void)
{
    if (usb_font >= 0)
        rb->font_unload(usb_font);
    usb_font = -1;
    usb_state = USB_NONE;
}

void shell_usb_tick(void)
{
    struct tm *tm = rb->get_time();
    if ((tm ? tm->tm_min : -1) == usb_min && rb->battery_level() == usb_lvl)
        return;
    usb_bar();
    rb->lcd_update_rect(0, 0, LCD_WIDTH, SB_H);
}

/* the big title the USB and battery screens share, centred */
static void big_title(int f, const char *s, int y, unsigned c)
{
    int tf = f >= 0 ? f : fonts[F_TITLE], w;
    rb->font_getstringsize((const unsigned char *)s, &w, NULL, tf);
    rb->lcd_setfont(tf);
    rb->lcd_set_foreground(c);
    rb->lcd_putsxy((LCD_WIDTH - w) / 2, y, (const unsigned char *)s);
}

/* ---------- restart after an update ---------- */
/* A new firmware copied over USB: restart now or later, on the selector of
   Time & Date, Restart chosen. The wheel or LEFT/RIGHT choose, SELECT
   answers, MENU is Later. Restarting, the screen says so and fills a bar
   as ROLO loads, flushes and jumps. */
#define UPD_SEG_Y   150
#define UPD_BAR_X   100
#define UPD_BAR_Y   170
#define UPD_BAR_W   120

/* the title, the subtitle under it whatever the theme's title font; the
   pair ends at bottom */
static void upd_screen(const char *title, const char *sub, int bottom)
{
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    usb_bar();
    int sy = bottom - font_h[F_SUB];
    big_title(-1, title, sy - font_h[F_TITLE], C_FG);
    text((LCD_WIDTH - text_w(sub, F_SUB)) / 2, sy, sub, F_SUB, C_MUTED);
}

static void upd_draw(struct tween *seg, unsigned long now)
{
    upd_screen("Update installed", "Restart your iPod to use it", UPD_SEG_Y - 18);
    int x0 = HOME_X, w = (LCD_WIDTH - 2 * HOME_X) / 2, y = UPD_SEG_Y;
    int at = tw_at(seg, now);
    fill_r(x0, y, 2 * w, 30, met->radius, C_SURFACE, 256);
    fill_r(x0 + w * at / 256, y, w, 30, met->radius, C_ACCENT, 256);
    static const char *const lab[2] = { "Restart", "Later" };
    for (int k = 0; k < 2; k++)
    {
        /* the label under the box turns as the box comes over it */
        int on = 256 - clampi(at - k * 256 < 0 ? k * 256 - at : at - k * 256, 0, 256);
        text(x0 + k * w + (w - text_w(lab[k], F_LIST)) / 2,
             y + (30 - font_h[F_LIST]) / 2, lab[k], F_LIST, mix(C_FG, C_ONSEL, on));
    }
    rb->lcd_update();
}

/* ROLO's steps: 0 loading, 1 loaded, 2 flushed, 3 jumping */
static void UNUSED_ATTR upd_progress(int step)
{
    if (step == 0)
        upd_screen("Restarting", "Back in a few seconds", UPD_BAR_Y - 18);
    fill_r(UPD_BAR_X, UPD_BAR_Y, UPD_BAR_W, 4, met->radius ? 2 : 0, C_SURFACE, 256);
    int w = UPD_BAR_W * (step + 1) / 4;
    fill_r(UPD_BAR_X, UPD_BAR_Y, w, 4, met->radius ? 2 : 0, C_ACCENT, 256);
    rb->lcd_update();
}

/* -1: the interface is not up, the core asks; 0: later; 1: restart, the
   restarting screen up and ROLO set to fill its bar */
int shell_ask_restart(void)
{
    if (!ready)
        return -1;
    struct tween seg;
    int sel = 0;
    tw_set(&seg, 0);
    rb->backlight_on();
    rb->button_clear_queue();
    for (;;)
    {
        unsigned long now = NOW_US();
        upd_draw(&seg, now);
        long b = rb->button_get_w_tmo(tw_moving(&seg, now) ? 1 : HZ);
        if (b == BUTTON_NONE)
            continue;
        if (b & SYS_EVENT)
        {
            /* plugged in again: asked again once it is out */
            if (rb->default_event_handler(b) == SYS_USB_CONNECTED)
            {
                sel = 1;
                break;
            }
            continue;
        }
        int to = sel;
        switch (b)
        {
            case BUTTON_SCROLL_FWD: case BUTTON_SCROLL_FWD | BUTTON_REPEAT:
            case BUTTON_RIGHT:
                to = 1;
                break;
            case BUTTON_SCROLL_BACK: case BUTTON_SCROLL_BACK | BUTTON_REPEAT:
            case BUTTON_LEFT:
                to = 0;
                break;
        }
        if (to != sel)
        {
            tick();
            sel = to;
            /* now, not the frame's: the wait may have lasted seconds */
            tw_go(&seg, sel * 256, NOW_US(), T_CLK_STEP);
        }
        if (b == (BUTTON_SELECT | BUTTON_REL))
            break;
        if (b == (BUTTON_MENU | BUTTON_REL))
        {
            sel = 1;
            break;
        }
    }
    if (sel == 0)
    {
#ifdef HAVE_ROLO
        rolo_progress = upd_progress;
#endif
        return 1;
    }
    upd_dirty = true;
    return 0;
}

/* ---------- the charging screen: the iPod turned off as it charges ---------- */
/* Turned off with power in, the iPod stays up on this screen instead,
   playback paused, the backlight going off as it does unplugged. Power
   out, it turns off; a button pressed while lit goes home; turned off
   again, it is. The way in is the USB screen's: the battery, the title,
   the subtitle rising into place one after the other, the level filling
   up behind, then its mark: the bolt fading in, or once full, the tick
   drawing itself. Charging becoming charged fills the rest up, the bolt
   and the texts fading out, the new ones rising in. */
#define BATT_X      118     /* the mock-ups' battery, 96x52 */
#define BATT_Y      62
#define LVL_X0      Q6(4.5) /* the level's span in it, 1/64 px */
#define LVL_X1      Q6(78.5)
#define LVL_Y0      8
#define LVL_Y1      44
#define LVL_R       Q6(2)   /* its right corners, part full */
#define T_LVL_IN    250     /* ms, the level starts filling, from the way in */
#define T_FILL      700     /* ms, empty to full */
#define T_BOLT      200
#define T_SWAP_OUT  150     /* ms, the texts and the bolt going */
enum { CH_CHARGING, CH_CHARGED };
struct charge {
    int st, lvl, from;      /* the state; its level, the one it fills from, 0..256 */
    bool again;             /* charging become charged: the battery already up */
    char pct[8], was[8];    /* charging's subtitle, now and as it goes */
};
static const char *const charge_title[] = { "Charging", "Charged" };
static int charge_font = -1;

/* full: the charger done, or the gauge at the top */
static bool charge_full(int pct)
{
    return pct >= 100 || (pct >= 90 && !rb->charging_state());
}

/* the level f 0..256 of the battery at x, y, vis 0..256: the full one cut
   at its right edge, its corners rounded */
static void batt_level(int x, int y, int f, int vis)
{
    if (f <= 0 || vis <= 0)
        return;
    if (f >= 256)
    {
        paint_mask(x, y, ART_BATT_FULL_W, ART_BATT_FULL_H, art_batt_full, C_ACCENT, vis);
        return;
    }
    int r = LVL_X0 + (LVL_X1 - LVL_X0) * f / 256;
    int iw = MIN((r >> 6) + 1, ART_BATT_FULL_W);
    for (int j = LVL_Y0; j < LVL_Y1; j++)
    {
        const unsigned char *m = art_batt_full + j * ART_BATT_FULL_W;
        fb_data *d = fb + (y + j) * fb_stride + x;
        int cy = j * 64 + 32;
        int ey = MAX(Q6(LVL_Y0) + LVL_R - cy, cy - (Q6(LVL_Y1) - LVL_R));
        for (int i = 0; i < iw; i++)
        {
            if (!m[i])
                continue;
            int ex = i * 64 + 32 - (r - LVL_R);
            int c = ex > 0 && ey > 0 ? cov64(LVL_R - isqrt(ex * ex + ey * ey))
                                     : cov64(r - (i * 64 + 32));
            if (c)
                d[i] = mix(d[i], C_ACCENT,
                           ((m[i] + (m[i] >> 7)) * c >> 6) * vis >> 8);
        }
    }
}

/* the tick on the full level, drawn 0..256 of its way */
static void batt_tick(int x, int y, int drawn)
{
    int sl = drawn * (255 + 8) / 256;
    x += ART_BATT_TICK_X;
    y += ART_BATT_TICK_Y;
    for (int j = 0; j < ART_BATT_TICK_H; j++)
    {
        const unsigned char *m = art_batt_tick + j * ART_BATT_TICK_W;
        const unsigned char *u = art_batt_tick_pos + j * ART_BATT_TICK_W;
        fb_data *d = fb + (y + j) * fb_stride + x;
        for (int i = 0; i < ART_BATT_TICK_W; i++)
        {
            /* the drawn end softened over about a pixel */
            int f = m[i] ? clampi((sl - u[i]) * 32, 0, 256) : 0;
            if (f)
                d[i] = mix(d[i], C_ONSEL, (m[i] + (m[i] >> 7)) * f >> 8);
        }
    }
}

/* how long its way in lasts, ms */
static long charge_len(const struct charge *c)
{
    long fill = T_FILL * (c->lvl - c->from) / 256;
    long mark = (c->again ? T_SWAP_OUT : T_LVL_IN) + fill
                + (c->st == CH_CHARGED ? T_TICK_DRAW : T_BOLT);
    return MAX(mark, c->again ? T_SWAP_OUT + 70 + T_USB_RISE : 130 + T_USB_RISE);
}

/* a part rising into place, e ms after it starts: how far, 0..256 */
static int rise(long e)
{
    return e <= 0 ? 0 : ease(MIN(256, (int)(e * 256 / T_USB_RISE)));
}

/* its way in, t ms along */
static void charge_frame(const struct charge *c, long t)
{
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    int pb = c->again ? 256 : rise(t);
    int by = BATT_Y + USB_RISE * (256 - pb) / 256;
    paint_mask(BATT_X, by, ART_BATT_BODY_W, ART_BATT_BODY_H, art_batt_body, C_LINE, pb);
    /* charging become charged: the bolt gone before the rest fills */
    long l0 = c->again ? T_SWAP_OUT : T_LVL_IN, fill_ms = T_FILL * (c->lvl - c->from) / 256;
    int f = c->lvl;
    if (t < l0 + fill_ms)
        f = c->from + (c->lvl - c->from)
                      * ease(clampi((int)((t - l0) * 256 / MAX(fill_ms, 1)), 0, 256)) / 256;
    batt_level(BATT_X, by, f, pb);
    long e = t - l0 - fill_ms;     /* into the mark */
    if (c->st == CH_CHARGED)
    {
        if (e > 0)
            batt_tick(BATT_X, by, ease(MIN(256, (int)(e * 256 / T_TICK_DRAW))));
    }
    else if (e > 0)
    {
        int v = MIN(256, (int)(e * 256 / T_BOLT)) * pb >> 8;
        int bx = BATT_X + ART_BATT_BOLT_X, bby = by + ART_BATT_BOLT_Y;
        paint_mask(bx, bby, ART_BATT_BOLT_EDGE_W, ART_BATT_BOLT_EDGE_H,
                   art_batt_bolt_edge, C_ACCENT, v);
        paint_mask(bx, bby, ART_BATT_BOLT_W, ART_BATT_BOLT_H, art_batt_bolt, C_ONSEL, v);
    }
    long t0 = 70;               /* the title's start, the subtitle 60 ms on */
    if (c->again)
    {
        /* charging's texts and bolt going */
        int v = 256 - MIN(256, (int)(t * 256 / T_SWAP_OUT));
        if (v > 0)
        {
            big_title(charge_font, charge_title[CH_CHARGING], 140, mix(C_BG, C_FG, v));
            text((LCD_WIDTH - text_w(c->was, F_SUB)) / 2, 173, c->was, F_SUB,
                 mix(C_BG, C_MUTED, v));
            int bx = BATT_X + ART_BATT_BOLT_X, bby = by + ART_BATT_BOLT_Y;
            paint_mask(bx, bby, ART_BATT_BOLT_EDGE_W, ART_BATT_BOLT_EDGE_H,
                       art_batt_bolt_edge, C_ACCENT, v);
            paint_mask(bx, bby, ART_BATT_BOLT_W, ART_BATT_BOLT_H, art_batt_bolt, C_ONSEL, v);
        }
        t0 = T_SWAP_OUT;
    }
    int p = rise(t - t0);
    if (p)
        big_title(charge_font, charge_title[c->st], 140 + USB_RISE * (256 - p) / 256,
                  mix(C_BG, C_FG, p));
    const char *sub = c->st == CH_CHARGED ? "You can unplug your iPod" : c->pct;
    p = rise(t - t0 - 60);
    if (p)
        text((LCD_WIDTH - text_w(sub, F_SUB)) / 2, 173 + USB_RISE * (256 - p) / 256,
             sub, F_SUB, mix(C_BG, C_MUTED, p));
}

/* the level now; false if it did not change */
static bool charge_read(struct charge *c)
{
    int pct = clampi(rb->battery_level(), 0, 100);
    char s[8];
    rb->snprintf(s, sizeof(s), "%d%%", pct);
    int lvl = charge_full(pct) ? 256 : pct * 256 / 100;
    if (lvl == c->lvl && !rb->strcmp(s, c->pct))
        return false;
    rb->strlcpy(c->pct, s, sizeof(c->pct));
    c->lvl = lvl;
    return true;
}

/* until a button goes home; or it turns off */
static void charge_screen(void)
{
    if (rb->audio_status() & AUDIO_STATUS_PLAY)
        rb->audio_pause();
    /* dark as soon as unplugged it would be */
    rb->backlight_set_timeout_plugged(rb->global_settings->backlight_timeout);
    rb->viewportmanager_theme_enable(SCREEN_MAIN, false, NULL);
    rb->lcd_set_viewport(&vp_full);
    use_full();
    charge_font = rb->font_load(big_font_files[font_theme]);

    struct charge c = { .lvl = -1 };
    charge_read(&c);
    c.st = c.lvl >= 256 ? CH_CHARGED : CH_CHARGING;
    unsigned long t0 = NOW_US();
    bool up = false, dirty = true;
    bool armed = false;     /* the press that turned it off let go */
    bool lit_press = false; /* a button went down with the screen lit */
    bool off = false, asked = false;
    long poll = *rb->current_tick + HZ;
    for (;;)
    {
        long t = (long)((NOW_US() - t0) / 1000);
        bool moving = t < charge_len(&c);
        if (moving || dirty)
        {
            charge_frame(&c, moving ? t : charge_len(&c));
            rb->lcd_update();
            dirty = false;
        }
        boost(&up, moving);
        bool lit = rb->is_backlight_on(true);
        long b = moving ? rb->button_get(false) : rb->button_get_w_tmo(HZ);
        if (moving)
            rb->yield();
        if (!rb->button_status())
            armed = true;
        if (!rb->charger_inserted() && !asked)
        {
            /* power out: off, as it was asked to be */
            asked = true;
            rb->sys_poweroff();
        }
        if (b == SYS_POWEROFF)
        {
            if (!asked && !armed)
            {
                cancel_shutdown();  /* the same press, still held */
                continue;
            }
            off = true;
            break;
        }
        if (b & SYS_EVENT)
        {
            if (rb->default_event_handler(b) == SYS_USB_CONNECTED)
                break;
            dirty = true;
            continue;
        }
        if (b != BUTTON_NONE)
        {
            dirty = true;       /* the screen maybe asleep */
            long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
            if (base & (BUTTON_SCROLL_FWD | BUTTON_SCROLL_BACK))
                continue;       /* the wheel only lights it */
            if (!(b & (BUTTON_REL | BUTTON_REPEAT)))
                lit_press = lit;
            else if ((b & BUTTON_REL) && lit_press)
                break;
            continue;
        }
        if (TIME_AFTER(*rb->current_tick, poll))
        {
            poll = *rb->current_tick + HZ;
            int was = c.st;
            int from = c.lvl;
            rb->strlcpy(c.was, c.pct, sizeof(c.was));
            if (charge_read(&c))
            {
                if (was == CH_CHARGING && c.lvl >= 256)
                {
                    c.st = CH_CHARGED;
                    c.again = true;
                    c.from = from;
                    t0 = NOW_US();
                    rb->backlight_on();
                }
                dirty = true;
            }
        }
    }
    boost(&up, false);
    if (charge_font >= 0)
        rb->font_unload(charge_font);
    charge_font = -1;
    rb->backlight_set_timeout_plugged(rb->global_settings->backlight_timeout_plugged);
    rb->viewportmanager_theme_undo(SCREEN_MAIN, false);
    /* off: the core's way, back home if it cannot */
    if (off)
        rb->default_event_handler(SYS_POWEROFF);
}

/* ---------- the core's splashes, as toasts ---------- */
/* The core's messages by what they ask of the user (its lang IDs). One
   given by its ID is found by it; one composed ("%s %s") by its start. */
static const struct { short id; char kind; } toast_kinds[] = {
    { LANG_CANCEL, TK_CANCEL },
    { LANG_TIMEOUT, TK_CANCEL },
    { LANG_WARNING_BATTERY_EMPTY, TK_EMPTY },
    { LANG_SETTINGS_SAVED, TK_DONE },
    { LANG_RESET_DONE_CLEAR, TK_DONE },
    { LANG_MARKED_PLAYED, TK_DONE },
    { LANG_MARKED_UNPLAYED, TK_DONE },
    { LANG_BOOKMARK_CREATE_SUCCESS, TK_DONE },
    { LANG_SETTINGS_LOADED, TK_DONE },
    { LANG_LANGUAGE_LOADED, TK_DONE },
    { LANG_KEYBOARD_LOADED, TK_DONE },
    { LANG_QUEUE_LAST, TK_DONE },
    { LANG_PLEASE_REBOOT, TK_WARN },
    { LANG_WARNING_BATTERY_LOW, TK_WARN },
    { LANG_DISK_FULL, TK_WARN },
    { LANG_COLOR_UNACCEPTABLE, TK_WARN },
    { LANG_PLUGIN_WRONG_VERSION, TK_WARN },
    { LANG_PLUGIN_WRONG_MODEL, TK_WARN },
    { LANG_REC_DIR_NOT_WRITABLE, TK_WARN },
    { LANG_FAILED, TK_ERROR },
    { LANG_READ_FAILED, TK_ERROR },
    { LANG_PLAYLIST_DIRECTORY_ACCESS_ERROR, TK_ERROR },
    { LANG_PLAYLIST_ACCESS_ERROR, TK_ERROR },
    { LANG_PLAYLIST_CONTROL_ACCESS_ERROR, TK_ERROR },
    { LANG_PLAYLIST_CONTROL_INVALID, TK_ERROR },
    { LANG_PLAYLIST_BUFFER_FULL, TK_ERROR },
    { LANG_PLUGIN_CANT_OPEN, TK_ERROR },
    { LANG_PLUGIN_ERROR, TK_ERROR },
    { LANG_OPEN_PLUGIN_NOT_A_PLUGIN, TK_ERROR },
    { LANG_FILE_NOT_FOUND, TK_ERROR },
    { LANG_FONT_LOAD_ERROR, TK_ERROR },
    { LANG_SHOWDIR_BUFFER_FULL, TK_ERROR },
    { LANG_FILETYPES_FULL, TK_ERROR },
    { LANG_BOOKMARK_CREATE_FAILURE, TK_ERROR },
    { LANG_WAIT, TK_WAIT },
    { LANG_SCANNING_DISK, TK_WAIT },
    { LANG_TAGCACHE_INIT, TK_WAIT },
    { LANG_BUILDING_DATABASE, TK_WAIT },
    { LANG_PLAYLIST_SEARCH_MSG, TK_WAIT },
    { LANG_PLAYLIST_INSERT_COUNT, TK_WAIT },
    { LANG_DB_COMMIT_WAIT, TK_WAIT },
    { LANG_CREATING, TK_WAIT },
};

/* the rest: what stays up while the core works is a wait, else news */
static int toast_kind(long id, const char *s, int ticks)
{
    for (unsigned i = 0; i < ARRAYLEN(toast_kinds); i++)
        if (id == toast_kinds[i].id)
            return toast_kinds[i].kind;
    if (id < 0)
        for (unsigned i = 0; i < ARRAYLEN(toast_kinds); i++)
        {
            const char *p = (const char *)rb->str(toast_kinds[i].id);
            size_t n = strcspn(p, "%");
            if (n >= 4 && !strncmp(s, p, n))
                return toast_kinds[i].kind;
        }
    return ticks ? TK_INFO : TK_WAIT;
}

/* the screen as the core had it, its viewport back after */
static struct viewport *toast_vp(void)
{
    struct viewport *last = rb->lcd_set_viewport(&vp_full);
    use_full();
    return last;
}

/* drawn at once, left up: the core redraws its screen when done */
static void toast_still(const struct toast *t)
{
    struct viewport *last = toast_vp();
    rb->lcd_scroll_stop();
    toast_draw(t, 0, 256);
    int h = toast_h(t) + TOAST_M;
    rb->lcd_update_rect(0, LCD_HEIGHT - h, LCD_WIDTH, h);
    rb->lcd_set_viewport(last);
    wait_shown = true;
}

/* over a core screen: in, held, out, the rows under it given back */
static void toast_block(const struct toast *t)
{
    static fb_data under[TOAST_SPAN * LCD_WIDTH];
    struct viewport *last = toast_vp();
    rb->lcd_scroll_stop();
    int y0 = LCD_HEIGHT - TOAST_SPAN;
    for (int j = 0; j < TOAST_SPAN; j++)
        rb->memcpy(&under[j * LCD_WIDTH], fb + (y0 + j) * fb_stride,
                   LCD_WIDTH * sizeof(fb_data));
    bool up = false;
    unsigned long t0 = NOW_US();
    for (;;)
    {
        long ms = (long)((NOW_US() - t0) / 1000);
        int dy, vis;
        bool on = toast_at(t, ms, &dy, &vis);
        for (int j = 0; j < TOAST_SPAN; j++)
            rb->memcpy(fb + (y0 + j) * fb_stride, &under[j * LCD_WIDTH],
                       LCD_WIDTH * sizeof(fb_data));
        if (on)
            toast_draw(t, dy, vis);
        rb->lcd_update_rect(0, y0, LCD_WIDTH, TOAST_SPAN);
        if (!on)
            break;
        bool moving = ms < T_TOAST_IN || ms >= T_TOAST_IN + toast_hold[(int)t->kind];
        boost(&up, moving);
        if (moving)
            rb->yield();
        else
            rb->sleep(MAX(1, (T_TOAST_IN + toast_hold[(int)t->kind] - ms) * HZ / 1000));
    }
    boost(&up, false);
    rb->lcd_set_viewport(last);
}

/* the battery empty, the core shutting down: the charging screen's layout */
static void empty_screen(void)
{
    struct viewport *last = toast_vp();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    paint_mask(BATT_X, BATT_Y, ART_BATT_BODY_W, ART_BATT_BODY_H, art_batt_body, C_LINE, 256);
    paint_mask(BATT_X, BATT_Y, ART_BATT_SLIVER_W, ART_BATT_SLIVER_H, art_batt_sliver,
               C_EMPTY, 256);
    static const char sub[] = "Connect your iPod to charge it";
    int f = rb->font_load(big_font_files[font_theme]);
    big_title(f, "Battery empty", 140, C_FG);
    text((LCD_WIDTH - text_w(sub, F_SUB)) / 2, 173, sub, F_SUB, C_MUTED);
    rb->lcd_update();
    if (f >= 0)
        rb->font_unload(f);
    rb->backlight_on();
    rb->lcd_set_viewport(last);
}

bool shell_shutdown(void)
{
    if (!ready)
        return false;
    rb->lcd_scroll_stop();
    rb->backlight_off();
    return true;
}

bool shell_splash(int ticks, long id, const char *fmt, va_list ap)
{
    if (!ready)
        return false;
    char buf[160];
    rb->vsnprintf(buf, sizeof(buf), fmt, ap);
    int kind = toast_kind(id, buf, ticks);
    if (kind == TK_CANCEL)
        return true;    /* the screen it goes back to says it */
    if (kind == TK_EMPTY)
    {
        empty_screen();
        return true;
    }
    struct toast t = { .kind = kind, .icon = TI_KIND, .bar = -1 };
    toast_text(&t, buf);
    if (!ticks || kind == TK_WAIT)
        toast_still(&t);
    else if (live)
        toast_show(kind, TI_KIND, t.title, t.detail);
    else
        toast_block(&t);
    return true;
}

bool shell_splash_progress(int current, int total, const char *fmt, va_list ap)
{
    if (!ready)
        return false;
    char buf[160];
    rb->vsnprintf(buf, sizeof(buf), fmt, ap);
    struct toast t = { .kind = TK_WAIT, .icon = TI_KIND,
                       .bar = total > 0 ? current * 256 / total : BAR_UNKNOWN };
    toast_text(&t, buf);
    toast_still(&t);
    return true;
}

int shell_screen(bool now_playing)
{
    if (!ready)
    {
        setup();
        show();
        open_home();
        ready = true;
    }
    else
        show();
    if (now_playing && rb->audio_status())
        np_toggle(true);
    for (;;)
    {
        quit = false;
        run();
        if (charge_go)
        {
            /* back home from it, as from USB */
            charge_go = false;
            hide();
            charge_screen();
            show();
            open_home();
            continue;
        }
        if (usb_back)
        {
            /* the screen again as on the way in: settings were applied
               anew once unplugged */
            usb_back = false;
            hide();
            show();
            open_home();
            continue;
        }
        hide();
        write_log();
        int lang = leave_lang;
        leave_lang = 0;
        int ret = system_panel_go(lang);
        if (ret != GO_TO_PREVIOUS && ret != MENU_ATTACHED_USB)
            return ret;
        /* the screen closed: back where the interface was, or home after
           USB */
        show();
        if (ret == MENU_ATTACHED_USB)
            open_home();
    }
}
