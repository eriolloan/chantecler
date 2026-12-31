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

#ifndef SHELL_SCENE_H
#define SHELL_SCENE_H

/* The scene graph and the frame. Shared between the shell's files;
   not part of the core contract (that is shell.h). */

#include "shell/shell_internal.h"
#include "shell/layout.h"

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
/* the order of the kinds is the order they are drawn in, bottom to top */
enum nkind { ND_HOME, ND_HPANEL, ND_HDR, ND_LIST, ND_TITLE, ND_STACK, ND_BART, ND_VIEW,
             ND_SHEET, ND_NPMETA, ND_NPPROG, ND_NPCHIPS, ND_ART, ND_QUEUE, ND_QS, ND_SB,
             ND_KINDS };
#define NID(k, i)   ((k) << 4 | (i))
#define NKIND(id)   ((id) >> 4)
#define HDR_COUNT   15      /* NID(ND_HDR, HDR_COUNT): Add Tracks' count */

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
        struct { int x, y, lines; uint32_t key, ukey; const char *file; } stack;
        struct { int py; } sheet;
        struct { int w; } sb;
    };
};
#define SCENE_MAX   16

extern struct node sc_a[SCENE_MAX];     /* the scene left */
extern int n_a;

/* where id sits in a captured scene, -1 when it was not in it */
int scene_find(const struct node *s, int n, int id);

extern const short tk_total[];  /* each transition's length, ms */
void draw_frame(void);          /* the whole screen, this frame */

const char *kind_name(int k);   /* a node kind's name, for the log */
bool art_fly_ok(void);          /* the cover may fly between its places */
extern char pod_art_path[MAX_PATH]; /* an episode of the show listed */
extern struct envelope vol_env; /* the volume overlay's fade */

#endif /* SHELL_SCENE_H */
