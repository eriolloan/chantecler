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

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include "config.h"
#include "system.h"
#include "kernel.h"
#include "file.h"
#include "lcd.h"
#include "inflate.h"
#include "metadata.h"
#include "metadata_common.h"
#include "png_load.h"

#define PNG_IN      4096    /* source bytes read at a time: a multiple of 4,
                               as base64 decodes by groups of 4 */
#define PNG_MAX_W   8192
#define PNG_MAX_H   32767
#define CHUNK(a, b, c, d) ((uint32_t)(a) << 24 | (uint32_t)(b) << 16 \
                           | (uint32_t)(c) << 8 | (uint32_t)(d))

static const unsigned char sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };

struct png {
    /* the source, as the picture's bytes */
    int fd, flags;
    unsigned long left;     /* source bytes not yet read */
    bool ff;                /* ID3 unsynchronisation: the last byte was 0xff */
    struct ogg_file ogg;
    unsigned char *in;
    int ip, ie;
    uint32_t idat;          /* bytes left in the IDAT chunk being read */
    /* the image */
    uint32_t w, h;
    uint32_t sh;            /* rows streamed: h, or pass 7's when interlaced */
    int depth, ctype, bits; /* bits: per pixel */
    int fbpp;               /* the filters' bytes per pixel */
    uint32_t rowbytes;
    unsigned char pal[256][4];
    uint16_t key[3];        /* tRNS of a grey or RGB image: that colour is clear */
    bool keyed;
    /* the stream: the interlaced passes not read, rows done, bytes into
       the row (its filter byte first) */
    uint32_t skip, y, col;
    unsigned char *cur, *prev, *rgb;
    /* the scaler: each output pixel the mean of its box of source pixels */
    int tw, th, ty, vrows;
    uint16_t *x0, *x1;
    uint32_t *hs, *vs;      /* a row's sums by output column, and by rows */
    fb_data *out;
    int bg[3];
};

bool png_signature(const unsigned char *buf)
{
    return !memcmp(buf, sig, sizeof(sig));
}

/* ---------- the source ---------- */
static int src_fill(struct png *p)
{
    p->ip = p->ie = 0;
    size_t want = MIN((unsigned long)PNG_IN, p->left);
    ssize_t n;
    if (p->flags & AA_FLAG_VORBIS_BASE64)
    {
        n = want >= 4 ? ogg_file_read(&p->ogg, p->in, want & ~3u) : 0;
        if (n <= 0)
            return p->left = 0;
        p->left -= n;
        n = base64_decode((const char *)p->in, n, p->in);
    }
    else
    {
        n = want ? read(p->fd, p->in, want) : 0;
        if (n <= 0)
            return p->left = 0;
        p->left -= n;
        if (p->flags & AA_FLAG_ID3_UNSYNC)
            n = id3_unsynchronize((char *)p->in, n, &p->ff);
    }
    p->ie = n;
    return n;
}

static int src_byte(struct png *p)
{
    if (p->ip == p->ie && !src_fill(p))
        return -1;
    return p->in[p->ip++];
}

/* n bytes into dst, or past them without dst */
static bool src_read(struct png *p, void *dst, uint32_t n)
{
    while (n)
    {
        if (p->ip == p->ie && !src_fill(p))
            return false;
        uint32_t k = MIN(n, (uint32_t)(p->ie - p->ip));
        if (dst)
        {
            memcpy(dst, p->in + p->ip, k);
            dst = (unsigned char *)dst + k;
        }
        p->ip += k;
        n -= k;
    }
    return true;
}

static bool src_u32(struct png *p, uint32_t *v)
{
    unsigned char b[4];
    if (!src_read(p, b, 4))
        return false;
    *v = CHUNK(b[0], b[1], b[2], b[3]);
    return true;
}

/* ---------- the header ---------- */
static int png_header(struct png *p)
{
    /* IHDR, past the signature and its length; from an Ogg comment, the
       picture is only found to its base64 group, and up to two of the
       signature's bytes may be missing */
    uint32_t win = 0;
    for (int i = 0; i < 24 && win != CHUNK('I', 'H', 'D', 'R'); i++)
    {
        int c = src_byte(p);
        if (c < 0)
            return -2;
        win = win << 8 | c;
    }
    unsigned char hd[13];
    if (win != CHUNK('I', 'H', 'D', 'R') || !src_read(p, hd, 13) || !src_read(p, NULL, 4))
        return -2;
    p->w = CHUNK(hd[0], hd[1], hd[2], hd[3]);
    p->h = CHUNK(hd[4], hd[5], hd[6], hd[7]);
    p->depth = hd[8];
    p->ctype = hd[9];
    static const unsigned char chans[7] = { 1, 0, 3, 1, 2, 0, 4 };
    int d = p->depth;
    bool ok = p->ctype <= 6 && chans[p->ctype]
              && (d == 1 || d == 2 || d == 4 || d == 8 || d == 16)
              && (d >= 8 || p->ctype == 0 || p->ctype == 3)
              && (d <= 8 || p->ctype != 3);
    if (!ok || hd[10] || hd[11] || hd[12] > 1
        || !p->w || !p->h || p->w > PNG_MAX_W || p->h > PNG_MAX_H)
        return -3;
    p->bits = chans[p->ctype] * d;
    p->rowbytes = (p->w * p->bits + 7) / 8;
    p->fbpp = MAX(1, p->bits / 8);
    for (int i = 0; i < 256; i++)
        p->pal[i][3] = 255;

    /* to the first IDAT: the palette and transparency kept, the rest passed */
    for (;;)
    {
        uint32_t len, type;
        if (!src_u32(p, &len) || !src_u32(p, &type) || type == CHUNK('I', 'E', 'N', 'D'))
            return -4;
        if (type == CHUNK('I', 'D', 'A', 'T'))
        {
            p->idat = len;
            break;
        }
        uint32_t used = 0;
        if (type == CHUNK('P', 'L', 'T', 'E') && p->ctype == 3)
            for (; used + 3 <= len && used < 3 * 256; used += 3)
                if (!src_read(p, p->pal[used / 3], 3))
                    return -4;
        if (type == CHUNK('t', 'R', 'N', 'S'))
        {
            if (p->ctype == 3)
                for (; used < len && used < 256; used++)
                {
                    int c = src_byte(p);
                    if (c < 0)
                        return -4;
                    p->pal[used][3] = c;
                }
            else if ((p->ctype == 0 && len >= 2) || (p->ctype == 2 && len >= 6))
            {
                unsigned char k[6];
                used = p->ctype ? 6 : 2;
                if (!src_read(p, k, used))
                    return -4;
                for (uint32_t i = 0; i < used / 2; i++)
                    p->key[i] = k[2 * i] << 8 | k[2 * i + 1];
                p->keyed = true;
            }
        }
        if (!src_read(p, NULL, len - used + 4))     /* and the CRC */
            return -4;
    }

    p->sh = p->h;
    if (hd[12])
    {
        /* Adam7: passes 1 to 6 passed over, pass 7 read, the odd rows */
        static const unsigned char a7[6][4] = {
            { 0, 0, 8, 8 }, { 4, 0, 8, 8 }, { 0, 4, 4, 8 },
            { 2, 0, 4, 4 }, { 0, 2, 2, 4 }, { 1, 0, 2, 2 } };
        for (int i = 0; i < 6; i++)
        {
            uint32_t pw = p->w > a7[i][0] ? (p->w - a7[i][0] + a7[i][2] - 1) / a7[i][2] : 0;
            uint32_t ph = p->h > a7[i][1] ? (p->h - a7[i][1] + a7[i][3] - 1) / a7[i][3] : 0;
            if (pw && ph)
                p->skip += ph * (1 + (pw * p->bits + 7) / 8);
        }
        p->sh = p->h / 2;
        if (!p->sh)
            return -3;
    }
    return 0;
}

/* ---------- the rows ---------- */
static bool unfilter(struct png *p)
{
    unsigned char *c = p->cur + 1;
    const unsigned char *u = p->prev + 1;
    uint32_t n = p->rowbytes, b = p->fbpp, i;
    switch (p->cur[0])
    {
    case 0:
        break;
    case 1:
        for (i = b; i < n; i++)
            c[i] += c[i - b];
        break;
    case 2:
        for (i = 0; i < n; i++)
            c[i] += u[i];
        break;
    case 3:
        for (i = 0; i < b; i++)
            c[i] += u[i] >> 1;
        for (; i < n; i++)
            c[i] += (c[i - b] + u[i]) >> 1;
        break;
    case 4:
        for (i = 0; i < b; i++)
            c[i] += u[i];
        for (; i < n; i++)
        {
            int a = c[i - b], up = u[i], ul = u[i - b];
            int pa = up - ul, pb = a - ul, pc = pa + pb;
            pa = pa < 0 ? -pa : pa;
            pb = pb < 0 ? -pb : pb;
            pc = pc < 0 ? -pc : pc;
            c[i] += pa <= pb && pa <= pc ? a : pb <= pc ? up : ul;
        }
        break;
    default:
        return false;
    }
    return true;
}

static inline unsigned sample(const unsigned char *s, uint32_t i, int depth)
{
    if (depth == 8)
        return s[i];
    if (depth == 16)
        return s[2 * i] << 8 | s[2 * i + 1];
    uint32_t bit = i * depth;
    return (s[bit >> 3] >> (8 - depth - (bit & 7))) & ((1u << depth) - 1);
}

static inline unsigned to8(unsigned v, int depth)
{
    return depth == 8 ? v : depth == 16 ? v >> 8 : v * 255 / ((1u << depth) - 1);
}

/* a pixel laid over the background */
static inline void put(const struct png *p, unsigned char *d,
                       unsigned r, unsigned g, unsigned b, unsigned a)
{
    if (a != 255)
    {
        r = (r * a + p->bg[0] * (255 - a) + 127) / 255;
        g = (g * a + p->bg[1] * (255 - a) + 127) / 255;
        b = (b * a + p->bg[2] * (255 - a) + 127) / 255;
    }
    d[0] = r;
    d[1] = g;
    d[2] = b;
}

/* the unfiltered row as 8-bit RGB, transparency laid over the background */
static void row_rgb(struct png *p)
{
    const unsigned char *s = p->cur + 1;
    unsigned char *d = p->rgb;
    uint32_t w = p->w, x;
    int dp = p->depth;
    if (dp == 8 && p->ctype == 2 && !p->keyed)
    {
        memcpy(d, s, w * 3);
        return;
    }
    if (dp == 8 && p->ctype == 6)
    {
        for (x = 0; x < w; x++, s += 4, d += 3)
            put(p, d, s[0], s[1], s[2], s[3]);
        return;
    }
    for (x = 0; x < w; x++, d += 3)
    {
        unsigned v, r, g, b, a = 255;
        switch (p->ctype)
        {
        case 0:
            v = sample(s, x, dp);
            if (p->keyed && v == p->key[0])
                a = 0;
            r = g = b = to8(v, dp);
            break;
        case 2:
            r = sample(s, 3 * x, dp);
            g = sample(s, 3 * x + 1, dp);
            b = sample(s, 3 * x + 2, dp);
            if (p->keyed && r == p->key[0] && g == p->key[1] && b == p->key[2])
                a = 0;
            r = to8(r, dp);
            g = to8(g, dp);
            b = to8(b, dp);
            break;
        case 3:
            v = sample(s, x, dp);
            r = p->pal[v][0];
            g = p->pal[v][1];
            b = p->pal[v][2];
            a = p->pal[v][3];
            break;
        case 4:
            r = g = b = to8(sample(s, 2 * x, dp), dp);
            a = to8(sample(s, 2 * x + 1, dp), dp);
            break;
        default:
            r = to8(sample(s, 4 * x, dp), dp);
            g = to8(sample(s, 4 * x + 1, dp), dp);
            b = to8(sample(s, 4 * x + 2, dp), dp);
            a = to8(sample(s, 4 * x + 3, dp), dp);
            break;
        }
        put(p, d, r, g, b, a);
    }
}

static inline uint32_t row_y0(const struct png *p, int ty)
{
    return (uint32_t)((uint64_t)ty * p->sh / p->th);
}

static inline uint32_t row_y1(const struct png *p, int ty)
{
    return MAX((uint32_t)((uint64_t)(ty + 1) * p->sh / p->th), row_y0(p, ty) + 1);
}

/* the row into the boxes of its output row(s); those it completes out */
static void row_scale(struct png *p)
{
    const unsigned char *s = p->rgb;
    uint32_t *hs = p->hs, *vs = p->vs;
    int tw = p->tw;
    for (int tx = 0; tx < tw; tx++)
    {
        uint32_t r = 0, g = 0, b = 0;
        for (uint32_t x = p->x0[tx]; x < p->x1[tx]; x++)
        {
            r += s[3 * x];
            g += s[3 * x + 1];
            b += s[3 * x + 2];
        }
        hs[3 * tx] = r;
        hs[3 * tx + 1] = g;
        hs[3 * tx + 2] = b;
    }
    for (int i = 0; i < 3 * tw; i++)
        vs[i] += hs[i];
    p->vrows++;
    /* scaled up, one row makes several */
    while (p->ty < p->th && row_y1(p, p->ty) == p->y + 1)
    {
        fb_data *o = p->out + p->ty * tw;
        for (int tx = 0; tx < tw; tx++)
        {
            uint32_t n = (p->x1[tx] - p->x0[tx]) * p->vrows;
            *o++ = FB_RGBPACK((vs[3 * tx] + n / 2) / n, (vs[3 * tx + 1] + n / 2) / n,
                              (vs[3 * tx + 2] + n / 2) / n);
        }
        p->ty++;
        bool again = p->ty < p->th && row_y0(p, p->ty) <= p->y;
        memcpy(vs, hs, 3 * tw * sizeof(*vs));
        if (!again)
            memset(vs, 0, 3 * tw * sizeof(*vs));
        p->vrows = again;
    }
}

/* the inflater's input: the IDAT chunks' contents, one after another */
static uint32_t png_read(void *block, uint32_t size, void *ctx)
{
    struct png *p = ctx;
    while (!p->idat)
    {
        /* this chunk's CRC, then the next: more of the stream, or its end */
        uint32_t len, type;
        if (!src_read(p, NULL, 4) || !src_u32(p, &len) || !src_u32(p, &type)
            || type != CHUNK('I', 'D', 'A', 'T'))
            return 0;
        p->idat = len;
    }
    if (p->ip == p->ie && !src_fill(p))
        return 0;
    uint32_t k = MIN(size, MIN(p->idat, (uint32_t)(p->ie - p->ip)));
    memcpy(block, p->in + p->ip, k);
    p->ip += k;
    p->idat -= k;
    return k;
}

/* the inflater's output: the filtered rows. Short of size stops it: a
   bad row, or every row in (the rest of the stream is not needed). */
static uint32_t png_write(const void *block, uint32_t size, void *ctx)
{
    struct png *p = ctx;
    const unsigned char *s = block;
    uint32_t n = size;
    while (n)
    {
        uint32_t k;
        if (p->skip)
        {
            k = MIN(p->skip, n);
            p->skip -= k;
            s += k;
            n -= k;
            continue;
        }
        k = MIN(n, p->rowbytes + 1 - p->col);
        memcpy(p->cur + p->col, s, k);
        p->col += k;
        s += k;
        n -= k;
        if (p->col <= p->rowbytes)
            continue;
        if (!unfilter(p))
            return 0;
        row_rgb(p);
        row_scale(p);
        unsigned char *t = p->prev;
        p->prev = p->cur;
        p->cur = t;
        p->col = 0;
        if (++p->y == p->sh)
            return 0;
        if (!(p->y & 7))
            yield();    /* others' turn, as the JPEG decoder gives it */
    }
    return size;
}

/* memory from the top of the buffer down, aligned; NULL below floor */
static void *take(unsigned char **top, const unsigned char *floor, size_t n, size_t align)
{
    if (*top < floor || (size_t)(*top - floor) < n + align)
        return NULL;
    *top = (unsigned char *)((uintptr_t)(*top - n) & ~(uintptr_t)(align - 1));
    return *top;
}

int clip_png_fd(int fd, int flags, unsigned long len,
                struct bitmap *bm, int maxsize, fb_data bg)
{
    unsigned char *base = bm->data, *top = base + maxsize;
    struct png *p = take(&top, base, sizeof(struct png), sizeof(long));
    if (!p)
        return -1;
    memset(p, 0, sizeof(*p));
    p->in = take(&top, base, PNG_IN, sizeof(long));
    if (!p->in)
        return -1;
    p->fd = fd;
    p->flags = flags;
    p->left = len ? len : (unsigned long)(ffilesize(fd) - lseek(fd, 0, SEEK_CUR));
    p->bg[0] = FB_UNPACK_RED(bg);
    p->bg[1] = FB_UNPACK_GREEN(bg);
    p->bg[2] = FB_UNPACK_BLUE(bg);
    if (flags & AA_FLAG_VORBIS_BASE64)
    {
        /* the comment's packet, from the start of the stream's to the
           picture: the reads go on through the pages it spans */
        off_t pic_pos = lseek(fd, 0, SEEK_CUR);
        int type = get_ogg_format_and_move_to_comments(fd, p->in);
        ogg_file_init(&p->ogg, fd, type, 0);
        bool found;
        do
        {
            long ahead = pic_pos - lseek(fd, 0, SEEK_CUR);
            found = ahead <= p->ogg.packet_remaining;
            if (ogg_file_read(&p->ogg, NULL, found ? ahead : p->ogg.packet_remaining) < 0)
                return -1;
        } while (!found);
    }

    int ret = png_header(p);
    if (ret < 0)
        return ret;

    /* the output's size: the image fit in the box, its aspect kept */
    int bw = bm->width, bh = bm->height;
    if ((uint64_t)p->w * bh >= (uint64_t)p->h * bw)
    {
        p->tw = bw;
        p->th = MAX(1, (int)(((uint64_t)p->h * bw + p->w / 2) / p->w));
    }
    else
    {
        p->th = bh;
        p->tw = MAX(1, (int)(((uint64_t)p->w * bh + p->h / 2) / p->h));
    }
    size_t out_bytes = (size_t)p->tw * p->th * sizeof(fb_data);
    p->out = (fb_data *)(void *)base;
    unsigned char *floor = base + out_bytes;
    struct inflate *it = take(&top, floor, inflate_size, inflate_align);
    p->cur = take(&top, floor, p->rowbytes + 1, 1);
    p->prev = take(&top, floor, p->rowbytes + 1, 1);
    p->rgb = take(&top, floor, p->w * 3, 1);
    p->hs = take(&top, floor, 3 * p->tw * sizeof(uint32_t), sizeof(uint32_t));
    p->vs = take(&top, floor, 3 * p->tw * sizeof(uint32_t), sizeof(uint32_t));
    p->x0 = take(&top, floor, p->tw * sizeof(uint16_t), sizeof(uint16_t));
    p->x1 = take(&top, floor, p->tw * sizeof(uint16_t), sizeof(uint16_t));
    if (!it || !p->cur || !p->prev || !p->rgb || !p->hs || !p->vs || !p->x0 || !p->x1)
        return -5;
    memset(p->prev, 0, p->rowbytes + 1);
    memset(p->vs, 0, 3 * p->tw * sizeof(uint32_t));
    for (int tx = 0; tx < p->tw; tx++)
    {
        p->x0[tx] = (uint64_t)tx * p->w / p->tw;
        p->x1[tx] = MAX((uint32_t)((uint64_t)(tx + 1) * p->w / p->tw), p->x0[tx] + 1u);
    }

    inflate(it, INFLATE_ZLIB, png_read, p, png_write, p);
    if (p->y != p->sh || p->ty != p->th)
        return -6;
    bm->width = p->tw;
    bm->height = p->th;
#ifdef HAVE_LCD_COLOR
    bm->alpha_offset = 0;
#endif
    return out_bytes;
}

int read_png_file(const char *path, struct bitmap *bm, int maxsize, fb_data bg)
{
    int fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    int ret = clip_png_fd(fd, 0, 0, bm, maxsize, bg);
    close(fd);
    return ret;
}
