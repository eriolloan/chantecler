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

/* The language screen: the .lng files of LANG_DIR, listed by name,
   the one in force marked. Picking one loads it and relabels the
   lists that name their rows from the core's strings. */

#include "plugin.h"
#include "language.h"
#include "shell/shell_internal.h"
#include "shell/chrome.h"
#include "shell/langs.h"
#include "shell/widgets.h"

/* ---------- languages ---------- */
/* the .lng files of LANG_DIR by name: a row's file is the name the
   setting keeps (lang_file), its label the same with a capital */
static void langs_load(struct column *c)
{
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    DIR *dir = rb->opendir(LANG_DIR);
    if (!dir)
        return;
    struct dirent *de;
    while ((de = rb->readdir(dir)))
    {
        char base[MAX_FILENAME];
        const char *dot = rb->strrchr((char *)de->d_name, '.');
        if (!dot || dot == (char *)de->d_name || rb->strcasecmp(dot, ".lng"))
            continue;
        rb->strlcpy(base, (char *)de->d_name,
                    MIN((size_t)(dot - (char *)de->d_name) + 1, sizeof(base)));
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        it->file = arena_str(a, base);
        if (base[0] >= 'a' && base[0] <= 'z')
            base[0] -= 'a' - 'A';
        it->name = arena_str(a, base);
        if (!it->file || !it->name)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        c->count++;
    }
    rb->closedir(dir);
    rb->qsort(c->items, c->count, sizeof(struct item), cmp_name);
}

/* the core's strings moved: the rows and headers naming them read them
   again */
static void lang_relabel(void)
{
    pcat_names();
    for (int d = 1; d <= depth; d++)
    {
        struct column *c = &cols[d];
        for (int i = 0; c->kind == K_PANEL && i < c->count; i++)
        {
            c->items[i].name = prow_label(&c->ps->rows[i]);
            c->items[i].fit_w = -1;
        }
        header_for(d);
    }
}

/* from General's Language row: the list on the language in use */
void langs_open(void)
{
    if (depth >= MAX_LEVELS - 1)
        return;
    struct column *n = &cols[depth + 1];
    reset_column(n, depth + 1);
    n->kind = K_LANGS;
    langs_load(n);
    int s = 0;
    for (int i = 0; i < n->count; i++)
        if (!rb->strcmp(n->items[i].file, rb->global_settings->lang_file))
            s = i;
    col_place(n, s);
    header_for(depth + 1);
    start_level(depth + 1, "enter");
}

/* a language loaded as the core's file browser loads one, and kept */
void lang_pick(const struct column *c)
{
    const struct item *it = &c->items[c->sel];
    if (!rb->strcmp(it->file, rb->global_settings->lang_file))
        return;
    char path[MAX_PATH];
    rb->snprintf(path, sizeof(path), LANG_DIR "/%s.lng", it->file);
    bool ok = !lang_core_load(path);
    if (ok)
    {
        set_file(path, (char *)rb->global_settings->lang_file);
        talk_init();    /* the voice of the same language */
        viewportmanager_theme_changed(THEME_LANGUAGE);
    }
    lang_relabel();
    if (ok)
        toast_show(TK_DONE, TI_KIND, rb->str(LANG_LANGUAGE_LOADED), it->name);
    else
        toast_show(TK_ERROR, TI_KIND, rb->str(LANG_FAILED), it->name);
}
