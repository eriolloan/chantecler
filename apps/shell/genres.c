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

/* Genres, which the tags spell many ways. "Pop, Rock" counts as Pop and
   as Rock; Hip Hop, Hip-Hop and HipHop are one genre, listed under the
   spelling the library uses most. A merged genre searches as one clause
   over its raw strings. */

#include "plugin.h"
#include "shell/shell_internal.h"

/* ---------- genres ---------- */
/* "Pop, Rock" counts as Pop and as Rock: a genre string splits on ","
   ";" "/" and " - " (a hyphen inside a word, as in Dance-pop, does not
   split). One atom per call, trimmed; where the next one starts back. */
static const char *genre_atom(const char *s, char *buf, size_t n)
{
    while (*s == ' ' || *s == ',' || *s == ';' || *s == '/')
        s++;
    if (!*s)
        return NULL;
    size_t len = 0;
    while (*s)
    {
        if (*s == ',' || *s == ';' || *s == '/')
            break;
        if (*s == ' ' && s[1] == '-' && s[2] == ' ')
        {
            s += 3;
            break;
        }
        if (len + 1 < n)
            buf[len++] = *s;
        s++;
    }
    while (len && buf[len - 1] == ' ')
        len--;
    buf[len] = '\0';
    return s;
}

static int lower(int ch)
{
    return ch >= 'A' && ch <= 'Z' ? ch + 32 : ch;
}

/* one genre through case, spaces and hyphens: Hip Hop / Hip-Hop,
   J-Pop / Jpop, Synth-pop / Synthpop */
static bool genre_same(const char *a, const char *b)
{
    for (;;)
    {
        while (*a == ' ' || *a == '-')
            a++;
        while (*b == ' ' || *b == '-')
            b++;
        if (!*a || !*b)
            return *a == *b;
        if (lower((unsigned char)*a) != lower((unsigned char)*b))
            return false;
        a++, b++;
    }
}

/* the genre column: the raw strings collapse into single genres, the
   most frequent spelling of each shows. A genre's item carries, in
   file, its raw strings '|'-joined for a clause over the tracks; one
   raw string alone leaves file empty, its seek filter is enough. */
void genres_merge(struct column *c)
{
    static char pat[4096];
    char ab[128];
    struct arena *a = c->ar;
    int nraw = c->count, first = c->count, count = c->count;
    for (int r = 0; r < nraw; r++)
    {
        for (const char *p = c->items[r].name; (p = genre_atom(p, ab, sizeof(ab))); )
        {
            if (!ab[0])
                continue;
            int j = first;
            while (j < count && rb->strcmp(c->items[j].name, ab))
                j++;
            if (j < count)
            {
                c->items[j].sort++;     /* this spelling, once more */
                continue;
            }
            struct item *it = arena_items(a, 1);
            if (!it)
                break;
            rb->memset(it, 0, sizeof(*it));
            it->name = rb->strcmp(c->items[r].name, ab) ? arena_str(a, ab)
                                                        : c->items[r].name;
            it->sort = 1;
            if (!it->name)
            {
                a->items_used -= sizeof(struct item);
                break;
            }
            count++;
        }
    }
    /* spelling variants fold together, the most frequent one stands */
    for (int i = first; i < count; i++)
        for (int j = i + 1; j < count; j++)
        {
            if (!genre_same(c->items[i].name, c->items[j].name))
                continue;
            if (c->items[j].sort > c->items[i].sort)
                c->items[i].name = c->items[j].name;
            c->items[i].sort += c->items[j].sort;
            rb->memmove(&c->items[j], &c->items[j + 1],
                        (count - j - 1) * sizeof(struct item));
            count--, j--;
        }
    /* each genre's raw strings */
    for (int i = first; i < count; i++)
    {
        struct item *it = &c->items[i];
        int n = 0, m = 0;
        for (int r = 0; r < nraw; r++)
        {
            bool in = false;
            for (const char *p = c->items[r].name;
                 !in && (p = genre_atom(p, ab, sizeof(ab))); )
                in = ab[0] && genre_same(ab, it->name);
            if (!in)
                continue;
            int l = rb->strlen(c->items[r].name);
            if (n + l + 2 > (int)sizeof(pat))
                continue;
            if (n)
                pat[n++] = '|';
            rb->memcpy(pat + n, c->items[r].name, l + 1);
            n += l;
            if (!m)
                it->seek = c->items[r].seek;
            m++;
        }
        it->file = m > 1 ? arena_str(a, pat) : NULL;
        it->sort = 0;
    }
    rb->memmove(c->items, &c->items[first], (count - first) * sizeof(struct item));
    c->count = count - first;
    a->items_used = (size_t)c->count * sizeof(struct item);
}

/* a column's filters on a search; a merged genre goes as one clause
   over its raw strings. The seek filter must stay off then: a filter
   on the clause's tag makes the core drop the clause. */
void add_filters(struct tagcache_search *tcs, const struct column *c)
{
    static struct tagcache_search_clause cl;
    for (int i = 0; i < c->nfilt; i++)
        if (!c->gpat || c->filt_tag[i] != tag_genre)
            rb->tagcache_search_add_filter(tcs, c->filt_tag[i], c->filt_seek[i]);
    if (c->gpat)
    {
        rb->memset(&cl, 0, sizeof(cl));
        cl.tag = tag_genre;
        cl.type = clause_oneof;
        cl.str = (char *)c->gpat;
        tagcache_search_add_clause(tcs, &cl);
    }
}
