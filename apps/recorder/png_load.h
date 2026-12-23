/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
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
#ifndef _PNG_LOAD_H
#define _PNG_LOAD_H

#include "lcd.h"

/* A PNG, as album art: streamed through the inflater a row at a time and
   area-averaged as it comes, so no more than a few rows of the image are
   ever held. It is scaled to fit bm->width x bm->height, keeping its
   aspect (up or down, as FORMAT_RESIZE | FORMAT_KEEP_ASPECT), into
   bm->data as native pixels, which bm->width and bm->height then give.
   Transparency is laid over bg. An interlaced image is read from its last
   pass alone, every other row at full width.
   maxsize: bm->data's room, the decoder's memory included: some 80 KB,
   plus three rows of the image at its stored depth.
   Returns the bytes of pixels written, or < 0. */

/* from fd's position, len bytes (0: to the end of the file); flags: an
   embedded picture's AA_FLAG_* */
int clip_png_fd(int fd, int flags, unsigned long len,
                struct bitmap *bm, int maxsize, fb_data bg);

int read_png_file(const char *path, struct bitmap *bm, int maxsize, fb_data bg);

/* the 8 bytes of a PNG's signature start buf */
bool png_signature(const unsigned char *buf);

#endif /* _PNG_LOAD_H */
