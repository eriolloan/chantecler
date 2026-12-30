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

/* The covers and the thread that loads them. What the rest of the
   interface asks of them is here; the cache's own machinery -- the
   index, the slots, the decode and the jobs -- stays private to art.c.

   On that thread: the decodes, the disk's wake, and the heavy half of a
   launch, which shell.c hands it (launch_job). It never writes the
   screen's state (struct shell_ui) nor a column: it fills its own slots
   and counts arrivals (art_arrival), which the main loop picks up. */

#ifndef _SHELL_ART_H_
#define _SHELL_ART_H_

/* the sizes the rest of the interface lays out against */
#define ART_S       140     /* a cover */
#define THUMB_S     32      /* a list row's */
#define STACK_BX    3       /* a playlist's second cover, under its first */
#define STACK_BY    2
#define STACK_DH    5       /* the stack is that much taller */

/* home's Music grid: the tile pool the loader fills and the grid draws;
   the pool holds every cell and the incoming faces of up to three flips */
#define HGP_S       56
#define HGP_PX      (HGP_S * HGP_S)
#define HGP_SLOTS   28
#define HG_COLS     5       /* one spare column: it enters on the right */
#define HG_ROWS     5
#define HG_N        (HG_COLS * HG_ROWS)
enum { HGP_FREE, HGP_WANT, HGP_OK, HGP_NONE };

struct column;

/* a cover and its key; with ukey, an episode's: without a cover of its
   own it shows its show's (ukey), which also stays under its own while
   that fades in */
struct cover { const fb_data *px, *under; uint32_t key, ukey; int fade, ufade; bool none; };

/* where a cover is looked for: an album's, what the track embeds, then
   its folder's image file (the core's album art setting is not read: no
   screen sets it); a show's, its folder's image file first, then the
   first of its episodes that embeds one; an episode's, only what it
   embeds */
enum { AH_ALBUM, AH_SHOW, AH_EPISODE };

#define ART_PX      (ART_S * ART_S)
/* an artist's albums have their covers read ahead into RAM, nearest the
   selection first: the cover is there as the wheel passes over them */
#define ALBUM_AHEAD 24
/* a decode's memory: its output and the decoder's own, carved out of
   shell_mem. A progressive JPEG is read at 1/4 scale where its
   coefficients fit beside the output, else at 1/8; this much keeps 1/4
   for home's cover up to the core's limit (1600 px), where 1/8 would be
   scaled up to the panel. */
#define ART_SCRATCH (640 * 1024)

/* a cover key: the album and who made it, so two albums of the same name
   keep their own covers; a name's alone; the playing track's */
uint32_t name_key(const char *s);
uint32_t album_key(const char *album, const char *artist);
uint32_t track_key(const struct mp3entry *id3);
/* the key answered "no cover" in an earlier session */
bool art_known_none(uint32_t key);

/* a cover, from RAM or the cache: NULL while it is being made. fade is
   filled with 0..256, none with whether the key is known to have none */
const fb_data *art_get(uint32_t key, int32_t seek, const char *path, int how,
                       bool big, int *fade, bool *none);
/* the same, into a struct cover: the stack's two, the fade and the size */
void cover_get(uint32_t key, uint32_t ukey, int32_t seek, const char *path, int how,
               bool big, struct cover *c);
/* the full-screen one home's panel shows */
const fb_data *hero_get(uint32_t key, int32_t seek, const char *path, int how,
                        int *fade);
/* a cover is still fading in: the frame after this one still moves */
bool art_fading(void);
/* the playing track's (NULL: none) cover, read ahead of home being asked
   for it */
void hero_prefetch(struct mp3entry *id3);

/* a cover drawn into the framebuffer, square s px, at x8/y8 size w8/h8 in
   1/256 px; blit_cover rounds to whole pixels where it can */
void blit_cover(const fb_data *src, int s, uint32_t key, int x8, int y8, int w8, int h8,
                int alpha);

/* the loader: its buffer out of shell_mem, its thread, its end */
void art_carve(char **buf, size_t *size);
void art_start(void);
void art_exit(void);
/* work waits for it */
void art_poke(void);
/* read the cache at the interface's priority while the screen waits */
void art_urgent(bool on);
/* once a frame, before anything is drawn */
void art_frame_begin(void);

/* home's panels: their snapshot on disk, read at start, written back by
   the loader when a walk changed them */
void panels_restore(void);
void pp_mark(void);

/* the loader's state the interface reads. The loader owns every one of
   these; the UI thread only looks, except where said. */
extern bool art_idle;               /* no job waits */
extern bool art_quit;               /* the thread is asked to end */
extern unsigned int art_tid;        /* 0 until it runs */
extern unsigned long art_arrival;   /* when the last cover came in */
extern unsigned long ui_move_us;    /* UI: the last frame that moved */
extern unsigned long ui_input_us;   /* UI: the last press or wheel notch */
/* home's full-screen cover */
#define HERO_S      LCD_HEIGHT

/* home's Music grid: the pool the loader fills, the cells the UI holds.
   hgp_state is the handshake -- the UI sets HGP_WANT with a seek, the
   loader answers HGP_OK or HGP_NONE. */
extern fb_data *hgp_px;
extern unsigned char hgp_state[HGP_SLOTS];
extern int32_t hgp_seek[HGP_SLOTS];
extern unsigned hgp_gen;            /* bumped as tiles land */
extern signed char hg_slot[HG_N];   /* UI: the pool slot each cell holds */
#define HG_BAG      64      /* random albums sampled for the grid to show */
extern int32_t hg_bag[2][HG_BAG];
extern int hg_bag_a, hg_bag_n, hg_bag_used;
extern bool hg_bag_want;
extern int hg_boot_n;
extern bool hg_save_want;
extern int hg_swept, hg_saved_n;

#endif /* _SHELL_ART_H_ */
