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

/* Legal Notices: the licences shipped in docs, read as one text. The
   screen owns the buffer, the line table and the scroll; what opens it
   calls legal_open, its buttons (legal_handle) and its drawing
   (draw_legal) go through the table of views (legal_view). */

#include "plugin.h"
#include "lang.h"
#include "shell/shell_internal.h"
#include "shell/legal.h"
#include "shell/widgets.h"

/* ---------- Legal Notices ---------- */
/* the licences in docs, read as one text: the lines the files wrap hard
   joined again into paragraphs, wrapped to the screen; a line of stars or
   dashes a rule. Read at the first open, again when the fonts change or
   when nothing was found. */
#define LEGAL_BUF   (32 * 1024)
#define LEGAL_LINES 1536
#define LEGAL_RULE  0xff            /* a line's len: a rule, no text */
#define LEGAL_Y0    (HDR_Y + font_h[F_SUB] + 12)
#define LEGAL_LH    (font_h[F_SUB] + 3)
static const struct { const char *file, *name; } legal_docs[] = {
    { ROCKBOX_DIR "/docs/COPYING.txt",  "GNU General Public License" },
    { ROCKBOX_DIR "/docs/LICENSES.txt", "Third-party licenses" },
};
#define NLEGAL ((int)ARRAYLEN(legal_docs))
static struct {
    char buf[LEGAL_BUF];            /* the paragraphs, each NUL-ended */
    struct { uint16_t off; uint8_t len; } l[LEGAL_LINES];
    int first[NLEGAL];              /* each document's first line, -1: absent */
    int n, top, gen;
} legal;                            /* in .bss: n 0 makes the first open read */

static bool legal_item(const char *s)
{
    if (*s == '-' || *s == '*' || *s == '(')
        return true;
    if (s[0] >= '0' && s[0] <= '9')
        s += s[1] >= '0' && s[1] <= '9' ? 2 : 1;
    else if (s[0] >= 'a' && s[0] <= 'z')
        s++;
    else
        return false;
    return *s == '.' || *s == ')';
}

static bool legal_rule(const char *s, const char *e)
{
    if (e - s < 8)
        return false;
    for (; s < e; s++)
        if (*s != '*' && *s != '-' && *s != '=' && *s != '_')
            return false;
    return true;
}

/* a file into the buffer from at, as paragraphs written over the lines
   read: a line joins the one before when that one ran long (the file
   wrapped it) and it starts no item; one blank paragraph for a run of
   blank lines, "\1" a rule. Never writes ahead of what it read. Returns
   the end. */
static int legal_read(const char *path, int at)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return at;
    int got = read(fd, legal.buf + at, LEGAL_BUF - 1 - at);
    close(fd);
    if (got <= 0)
        return at;
    char *r = legal.buf + at, *end = r + got, *w = r;
    bool open = false, empty = true;    /* the doc starts as after a blank */
    int prev = 0;                       /* the open paragraph's last line's length */
    while (r < end)
    {
        char *e = r;
        while (e < end && *e != '\n')
            e++;
        char *s = r, *t = e;
        while (s < t && (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\f'))
            s++;
        while (t > s && (t[-1] == ' ' || t[-1] == '\t' || t[-1] == '\r' || t[-1] == '\f'))
            t--;
        r = e + 1;
        if (s == t || legal_rule(s, t))
        {
            if (open)
                *w++ = '\0';
            open = false;
            if (s != t)
            {
                *w++ = '\1';
                *w++ = '\0';
                empty = false;
            }
            else if (!empty)
            {
                *w++ = '\0';
                empty = true;
            }
            continue;
        }
        if (open && prev >= 60 && !legal_item(s))
            *w++ = ' ';
        else if (open)
            *w++ = '\0';
        open = true;
        empty = false;
        prev = t - s;
        for (; s < t; s++)
        {
            char ch = *s == '\t' ? ' ' : *s;
            if (ch == ' ' && w[-1] == ' ')
                continue;
            *w++ = ch;
        }
    }
    if (open)
        *w++ = '\0';
    return w - legal.buf;
}

static void legal_line(int off, int len)
{
    if (legal.n >= LEGAL_LINES)
        return;
    legal.l[legal.n].off = off;
    legal.l[legal.n].len = len;
    legal.n++;
}

/* a paragraph into lines W wide, broken at a space, inside a word only
   when the word is wider than the line */
static void legal_wrap(const char *p, int W)
{
    struct font *pf = font_get(fonts[F_SUB]);
    while (*p)
    {
        while (*p == ' ')
            p++;
        const char *s = p, *brk = NULL;
        int w = 0;
        while (*p)
        {
            ucschar_t ch;
            const char *nx = (const char *)utf8decode((const unsigned char *)p, &ch);
            if (*p == ' ')
                brk = p;
            w += font_get_width(pf, ch);
            if (p > s && (w > W || nx - s > 127))
            {
                if (brk > s)
                    p = brk;
                break;
            }
            p = nx;
        }
        if (p > s)
            legal_line(s - legal.buf, p - s);
    }
}

static void legal_load(void)
{
    if (legal.gen == font_gen && legal.n)
        return;
    legal.gen = font_gen;
    legal.n = 0;
    int at = 0, W = LCD_WIDTH - 2 * HOME_X;
    for (int d = 0; d < NLEGAL; d++)
    {
        int from = at;
        at = legal_read(legal_docs[d].file, at);
        legal.first[d] = -1;
        if (at == from)
            continue;
        if (legal.n)
        {
            legal_line(0, 0);
            legal_line(0, LEGAL_RULE);
            legal_line(0, 0);
        }
        legal.first[d] = legal.n;
        for (const char *p = legal.buf + from; p < legal.buf + at; p += strlen(p) + 1)
        {
            if (!*p)
                legal_line(p - legal.buf, 0);
            else if (p[0] == '\1' && !p[1])
                legal_line(0, LEGAL_RULE);
            else
                legal_wrap(p, W);
        }
        while (legal.n > legal.first[d] && legal.l[legal.n - 1].len == 0)
            legal.n--;
    }
}

/* the lines on screen, and the furthest the text scrolls: one blank line
   left under the last one */
static int legal_shown(void)
{
    return (LCD_HEIGHT - LEGAL_Y0) / LEGAL_LH;
}

static int legal_span(void)
{
    return legal.n - legal_shown() + 1;
}

void legal_open(void)
{
    scene_capture();
    legal_load();
    legal.top = 0;
    ui.view = V_LEGAL;
    go(TK_VIEW_OPEN, "legal open");
}

static bool legal_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    switch (base)
    {
        case BUTTON_MENU:
            if (!(b & BUTTON_REL) || menu_long)
                return false;       /* held: the quick screen */
            scene_capture();
            ui.view = V_NONE;
            go(TK_VIEW_CLOSE, "legal close");
            return true;
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
            if (!(b & BUTTON_REL))
            {
                int step = (base == BUTTON_SCROLL_FWD ? 1 : -1) * wheel_notches();
                int top = clampi(legal.top + step, 0, MAX(0, legal_span()));
                if (top != legal.top)
                    tick();
                legal.top = top;
            }
            return true;
        case BUTTON_SELECT:
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            return true;
    }
    return false;
}

/* the title, the document the top line is in and how far down the text */
static void draw_legal(int dx, int alpha)
{
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    text_a(x0, TITLE_Y, str(LANG_LEGAL_NOTICES), F_TITLE, C_FG, alpha);
    char buf[128];
    int d = -1;
    for (int i = 0; i < NLEGAL; i++)
        if (legal.first[i] >= 0 && legal.first[i] <= legal.top)
            d = i;
    int span = legal_span();
    if (d < 0)
        strlcpy(buf, "Not installed", sizeof(buf));
    else
        snprintf(buf, sizeof(buf), "%s · %d%%", legal_docs[d].name,
                     span > 0 ? legal.top * 100 / span : 100);
    text_a(x0, HDR_Y, fitted(buf, fit_len(buf, F_SUB, W)), F_SUB, C_MUTED, alpha);
    int y = LEGAL_Y0, lh = LEGAL_LH;
    for (int i = legal.top; i < legal.n && y + lh <= LCD_HEIGHT; i++, y += lh)
    {
        int len = legal.l[i].len;
        if (len == LEGAL_RULE)
            fill_a(x0, y + lh / 2, W, 1, C_SEP, alpha);
        else if (len)
        {
            memcpy(buf, legal.buf + legal.l[i].off, len);
            buf[len] = '\0';
            text_a(x0, y, buf, F_SUB, C_FG, alpha);
        }
    }
}

const struct view legal_view = {
    .handle = legal_handle,
    .draw = draw_legal,
};
