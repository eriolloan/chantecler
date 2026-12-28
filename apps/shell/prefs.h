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

#ifndef _SHELL_PREFS_H_
#define _SHELL_PREFS_H_

/* The settings panels. Sound, Display and General, and the panels over
   them (Audio Effects, Battery): each is a list of rows bound to the
   core's own settings, which apply and save at once, or to one of the
   interface's that stands for several of the core's. This file owns
   the rows and their settings; the list they show in is a column like
   any other, drawn by rows.c and driven by input.c. */

#include "shell/shell_internal.h"

/* settings: the core's categories, each a panel of rows bound to the
   core's own settings, which apply and save at once; links open screens
   only the core has */
/* P_PANEL: a panel over this one, its off the PANEL_ index */
enum pkind { P_HEADER, P_SETTING, P_LINK, P_INFO, P_PANEL, P_ACTION };
/* P_ACTION's, in off: the database scanned now, or removed and built anew */
enum { ACT_UPDATE, ACT_REBUILD };
enum { PANEL_FX, PANEL_BATTERY };
/* what an info row reads, in its off */
enum { INFO_VERSION, INFO_STORAGE, INFO_BATTERY };
/* steps: a value SELECT steps through, though the core's setting is one
   that would slide */
struct prow { enum pkind kind; int lang; const char *text; size_t off; bool steps; };
/* Battery's switch, a setting of the shell's own with no field: the
   capacity set apart from the stock one */
#define OFF_BIG_BATT sizeof(struct user_settings)
#define BIG_BATT_SUB "Set its capacity for truer estimates"
#define PROWS_MAX 16

/* a panel's rows, those shown, and their settings; a category's panel
   and Audio Effects, over it, each have theirs */
struct pstate {
    const struct prow *src;
    int nsrc;
    struct prow rows[PROWS_MAX];
    const struct settings_list *set[PROWS_MAX];
    struct item items[PROWS_MAX];
};

/* the categories, each a panel of rows */
struct pcat { int lang; const struct prow *rows; int n; };
#define NPCATS 3        /* Sound, Display, General */
extern const struct pcat pcats[NPCATS];
extern struct item pcat_items[NPCATS];
void pcat_names(void);      /* their labels, the core's strings */
#define FX_ROWS_N 5
extern const struct prow fx_rows[FX_ROWS_N];    /* Audio Effects' rows */
#define BATTERY_ROWS_N 2
extern const struct prow battery_rows[BATTERY_ROWS_N];
extern bool big_batt;       /* Battery's switch: a capacity of its own */

/* a category's panel, and the one over it */
extern struct pstate pst[2];
/* n becomes the panel of src's rows that apply, its first one selected */
void panel_open(struct column *n, const struct prow *src, int nsrc,
                struct pstate *ps);

/* a row's label, the setting it is bound to (NULL for the rest), and
   how it behaves */
const char *prow_label(const struct prow *p);
const struct settings_list *prow_setting(const struct prow *p);
bool set_is(const struct settings_list *s, uint32_t f);
bool row_slides(const struct prow *p, const struct settings_list *s);
bool panel_slider(const struct column *c, int k);
/* the wheel steps a value either way, several steps when turned fast */
void setting_step(const struct settings_list *s, int dir, int notches);

/* a row opening while its slider has the wheel: 0..256, and its tween */
extern int edit_p;
extern struct tween tw_edit;

/* Normalize Volume keeps from clipping, settings saved before it too */
void rg_keep_noclip(void);

#endif /* _SHELL_PREFS_H_ */
