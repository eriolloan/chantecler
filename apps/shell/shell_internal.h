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

/* Shared between the shell's files; not part of the core contract (that
   is shell.h), and not the drawing kit (that is widgets.h): what the
   interface's own files tell each other. */

#ifndef _SHELL_INTERNAL_H_
#define _SHELL_INTERNAL_H_

#include "plugin.h"

/* a microsecond count as ms with one decimal, for the logs */
#define MS(us) (us) / 1000, (us) / 100 % 10

/* the track the core plays, NULL when nothing does */
struct mp3entry *playing_id3(void);

/* ---------- the screens ---------- */
/* what the browser shows; also home's rows, in this order */
enum { H_NP, H_MUSIC, H_PODCASTS, H_BOOKS, H_PLAYLISTS, H_SETTINGS, H_COUNT };
/* a screen of its own in place of the browser (the scene's ND_VIEW):
   Time & Date, Storage, Equalizer, Track Info, Legal Notices */
enum { V_NONE, V_CLOCK, V_STORAGE, V_EQ, V_INFO, V_KB, V_LEGAL };

/* screens and overlays; input precedence, highest first: keyboard >
   lifted row > full views (clock, storage, EQ, info, legal; Track Info
   keeps its keys over Now Playing, all but MENU) > quick screen > Now
   Playing (queue > chips > seek > volume) > home > a panel slider
   (editing) > the browser's list. handle() offers each button down this
   order; a handler may decline and let it fall through. Owned by the
   main loop; the covers' thread never writes it. */
struct shell_ui {
    bool home_on;       /* home is the screen, target state */
    int section;        /* what the browser shows (H_*) */
    int view;           /* full screen replacing the browser (V_*) */
    /* the view last opened is a page that pushes the screen out, not a
       panel over it: Track Info's; its close plays the same way */
    bool view_push;
    bool np_open;       /* Now Playing, target state */
    bool np_quick;      /* the chips take the wheel */
    int np_chip;
    bool q_open;        /* Up next, over Now Playing */
    bool qm_open;       /* Up next's menu, target state */
    bool qs_open;       /* the quick screen, a band over everything */
    int qs_page;
    int qs_sel;         /* the cell in focus, in reading order */
    /* lookup: the wheel, or a held PREV / NEXT, moves a target position */
    bool seek_on;
    int seek_hold;      /* -1 / 1 while PREV / NEXT is held */
    unsigned long seek_wind_t0, seek_wind_at;   /* held since, last moved */
    long seek_ms;
    unsigned long seek_t0;
    bool editing;       /* a panel slider holds the wheel */
    bool rate_edit;     /* the wheel sets the playing track's rating */
    bool tk_on;         /* a transition is running */
    int tkind;          /* enum tk, shell.c */
    unsigned long tk_t0;
    int cur_py;         /* the NP sheet's top edge, this frame */
    bool art_rides;     /* the cover leaves with the sheet, not alone */
    /* the flight's browser end is the selected row's thumbnail, not a
       cover of the level's own: on while the flight lasts */
    bool art_fly;
    /* decodes held until the pressed track sounds: the first buffering
       has the drive to itself. True exactly while a sound is being
       measured (snd_req != 0), set and cleared at its four sites. */
    bool art_hold;
};
extern struct shell_ui ui;

#endif /* _SHELL_INTERNAL_H_ */
