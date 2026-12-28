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

#ifndef SHELL_SHOWS_H
#define SHELL_SHOWS_H

/* The shows' and books' state. Shared between the shell's files; not
   part of the core contract (that is shell.h). */

#include "shell/shell_internal.h"

/* an episode marked played or unplayed, in the database and in the
   marks the interface keeps until a scan takes them in */
void ep_write(int idx, bool played);
void ep_set(int idx, const char *file, bool played);
void ep_toggle(void);
int ep_lookup(const char *file, bool *done);    /* EP_NEW / EP_PROG / EP_DONE */

/* the two home panels: the show and the book they stand on, read from
   the playing track or from the database */
void pod_reload(void);
void book_reload(void);
void pod_from_id3(const struct mp3entry *id3);
void bk_from_id3(const struct mp3entry *id3);
bool pod_watch(void);       /* its panel changed: draw again */
bool book_watch(void);
bool pod_live(void);        /* a show is playing */
bool book_live(void);


#endif /* SHELL_SHOWS_H */
