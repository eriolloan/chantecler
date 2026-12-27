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

/* The scene's geometry: what each level shows and where it sits. */

#ifndef _SHELL_LAYOUT_H_
#define _SHELL_LAYOUT_H_

/* home's labels sit in by their distance from the selection (a bell);
   off: one left edge, the text style alone marks the selection */
#define HOME_BELL   false
/* Now Playing's cover on home: true fills the panel's height and runs
   past its sides, cut at the panel's left edge; false sits it inside */
#define HOME_ART_FILL true

#define ROW2_H      (met->row2_h)
#define ROW2_SEL_H  (met->row2_sel_h)
#define ROW_EDIT_H  40      /* size.list.row-editing */
#define HEADER_H    22      /* size.list.header */
#define TEXT_INSET  4       /* space.list.text-inset */
#define FOCUS_Y     120     /* layout.focus.y */
#define ROOT_W      168
#define PASSIVE_X   (-48)   /* layout.passive.x */
#define ACTIVE_X    136     /* layout.active.x */
#define COL_W       168     /* layout.column.width */
#define COL_STEP    (ACTIVE_X - PASSIVE_X)
#define LIST_L      (HOME_X - TEXT_INSET)   /* every list's own margins */
#define LIST_R      (LCD_WIDTH - LIST_L)
#define TITLE_STEP  48      /* layout.title.step */
#define HDR_Y2      24      /* deeper levels: no title, the name heads the block */
#define HDR_BAR_W   56      /* a wait's bar, after its name in the header */
#define LEAD_CUT    (met->lead_cut)
#define ART2_X      184     /* layout.art.l2.x */
#define ART2_Y      (-40)   /* layout.art.l2.y */
#define ART2_H      140
#define WIDE_FOCUS  168     /* levels 2+: one list under the header and cover */
#define FADE_H      24      /* bg -> transparent band where lists get cut */
#define FADE_SOLID  2       /* its first rows wholly bg: the descenders of
                               a row cut by the status bar showed through */


/* header block: a name (2 lines max), a detail line and a count */
struct header {
    int font;
    char ctx[2][64];
    int lines;
    char sub[64];
    char count[80];
    bool hot;               /* the count is of rows checked: in the accent */
    bool busy;              /* the count names a work under way: */
    int wait;               /* its bar, db_progress()'s */
    bool apart;             /* Add Tracks': the count is a node of its own,
                               the one line that stays across its levels */
};

extern struct header hdrs[MAX_LEVELS];


/* the menu on the left half, the selected entry in a taller row; the
   panel on the right half shows what the entry holds */
#define HOME_LX     16      /* labels' block, left edge */
#define HROW_SEL_H  ROW_H   /* the selected entry keeps its row: only its type changes */
#define HPANEL_X    160
#define HP_SLIDE    24      /* a panel's content travels this far as it changes */
#define HART_X      (HPANEL_X + 10)
#define HART_Y      50


/* ---------- what each level shows ---------- */
/* Add Tracks' exit menu, over the library's root */
bool at_exit(int d);
/* one full-width list, no columns */
bool wide_at(int d);
/* level 1 named in the title, after its section's name */
bool subtitled(void);
/* the title stays on at this level */
bool titled(int d);
/* a cover shows with this level's list */
bool art_at(int d);
/* Add Tracks' two-pane level */
bool at_pane(int d);
/* Add Tracks' levels from 2 on: the count at the top */
bool addt_deep(int d);
/* Music's root beside a list: two columns */
bool root_pair(int d);
/* this frame a settings category's label is the title's */
extern bool sets_morph;
/* this frame the stack's covers fly, bit k the one of row k */
extern int stack_pair;

/* ---------- home ---------- */
int home_top(void);
/* the bell: how far in a label sits, by its distance from the selection
   (1/256 rows); 1/256 px */
int home_indent(int d);
/* where the selected label rests: what a section's title grows from */
void home_label_at(int k, int *x, int *y);

/* ---------- header blocks ---------- */
int hdr_y(int d);
int hdr_w(int d);
int hdr_top(int d);
int hdr_bottom(int d);
int hdr_nat(int d);
int count_y(int d);
int addt_top(void);
/* the line step inside a block */
int lead(int f);
/* the block's text, wrapped and cut to the level's width */
void set_header(int d, const char *ctx, const char *sub, const char *count);
/* the width the root's labels need, bold as the selected row draws them */
int root_lab_w(void);
int root_w(int d);

/* ---------- the columns ---------- */
/* where a column sits on screen, and the rows' grid in it */
/* fol: 256 = the list rests at its top and only scrolls once the
   selection passes the focus line */
struct slotpos { int x, w, top, focus, anchor, fol, pas; };
struct slotpos slot(int i, int d);
int act_x(int d);
int list_top(int d);
int title_x(int d);
/* the status bar is as wide as the active column reaches */
int sb_width(int d);
/* the cover of level d: its rectangle, and which cover it is */
void art_rect(int d, int *x, int *y, int *w, int *h);
void art_of_level(int d, uint32_t *key, int32_t *seek, uint32_t *ukey);

/* the episodes whose covers the last scenes showed (seek -4): the one
   selected and the one before, which a transition may still draw */
struct epart { uint32_t key; char path[MAX_PATH]; };
const struct epart *ep_art_of(uint32_t key);

#endif /* _SHELL_LAYOUT_H_ */
