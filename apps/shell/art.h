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
#define THUMB_GAP   8
#define STACK_BX    3       /* a playlist's second cover, under its first */
#define STACK_BY    2
#define STACK_DW    6       /* the stack is that much wider */
#define STACK_DH    5       /* and taller */
#define EP_W        18          /* an episode's state, at its row's end */
#define EP_DOT      Q6(4)       /* new: a filled dot of that radius */
#define EP_RING     Q6(4)       /* under way: a ring of that centre radius */
#define EP_STROKE   Q6(1.1)     /* its half stroke */
#define EP_TRACK    96          /* what is left of it, of 256 */

/* home's Music grid: the tile pool the loader fills and the grid draws */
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

/* where a cover is looked for: as the album art setting says; a show's,
   its folder's image file first, then the first of its episodes that
   embeds one; an episode's, only what it embeds */
enum { AH_SETTING, AH_SHOW, AH_EPISODE };

#define ART_PX      (ART_S * ART_S)
/* an artist's albums have their covers read ahead into RAM, nearest the
   selection first: the cover is there as the wheel passes over them */
#define ALBUM_AHEAD 24
/* a decode's memory: its output and the decoder's own, carved out of the
   plugin buffer */
#define ART_SCRATCH (640 * 1024)
/* ms, a cover that arrives fades in */
#define T_ART_FADE  150

/* a cover key: the album and who made it, so two albums of the same name
   keep their own covers; a name's alone; the playing track's */
uint32_t name_key(const char *s);
uint32_t album_key(const char *album, const char *artist);
uint32_t track_key(const struct mp3entry *id3);
/* the key answered "no cover" in an earlier session */
bool art_known_none(uint32_t key);

/* the lead of a list's labels: the thumbnail, wider by the stack's
   offsets where a row has one */
int lead_w(const struct column *c);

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
/* a cover arrived less than T_ART_FADE ago: the frame after this one
   still moves */
bool art_fading(void);
/* the playing track's cover, read ahead of home being asked for it */
void hero_prefetch(void);

/* a cover drawn into the framebuffer, square s px, at x8/y8 size w8/h8 in
   1/256 px; blit_cover rounds to whole pixels where it can */
void blit_cover(const fb_data *src, int s, uint32_t key, int x8, int y8, int w8, int h8,
                int alpha);
void scale_cover(const fb_data *src, int s, fb_data *dst, int dstride,
                 int x0, int x1, int y0, int y1,
                 int x8, int y8, int w8, int h8, int32_t k, int alpha);

/* the loader: its buffer out of the plugin's, its thread, its end */
void art_carve(char **buf, size_t *size);
void art_start(void);
void art_exit(void);
/* work waits for it */
void art_poke(void);
/* read the cache at the interface's priority while the screen waits */
void art_urgent(bool on);
/* once a frame, before anything is drawn */
void art_frame_begin(void);

/* the drive is spinning; the next read is the user's, so spin it up at
   the interface's priority */
bool disk_up(void);
void disk_for_user(void);
/* a cover the screen asked for is on its way into RAM */
bool ram_coming(void);

/* home's panels: their snapshot on disk, read at start, written back by
   the loader when a walk changed them */
void panels_restore(void);
void pp_mark(void);

/* the loader's state the interface reads. The loader owns every one of
   these; the UI thread only looks, except where said. */
/* the drive the loader must wake before its next read: the interface
   raises it, the loader spins it (device only) */
#ifndef SIMULATOR
extern unsigned char disk_wake_want;
#endif
extern bool art_idle;               /* no job waits */
extern bool art_quit;               /* the thread is asked to end */
extern unsigned int art_tid;        /* 0 until it runs */
extern const char *art_what;        /* the job under way, for the journal */
extern unsigned long art_arrival;   /* when the last cover came in */
extern unsigned long ui_move_us;    /* UI: the last frame that moved */
extern unsigned long ui_input_us;   /* UI: the last press or wheel notch */
/* home's full-screen cover */
#define HERO_S      LCD_HEIGHT

/* the database being built, as the panels and the header bar show it */
extern bool db_updating;            /* an update scan runs */
extern int db_checked;              /* its files so far */
extern int db_regens;               /* times a scan had the lists redone */
extern int db_gen_seen;             /* the changes the lists took in */
extern bool pod_known, bk_known;    /* a panel is restored or walked */
extern bool lib_asked;              /* UI: Update Library was pressed */
extern int lib_scans;               /* UI: the scan count then */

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
extern int hg_boot_n, hg_boot_used;
extern bool hg_save_want;
extern int hg_swept, hg_saved_n;

#endif /* _SHELL_ART_H_ */
