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

/* Measures what full-screen rendering costs on the running device: LCD
 * updates, fills, blits, software alpha crossfades, the core's alpha bitmap
 * path, scrolling and text, unboosted and boosted, and how many full-screen
 * RGB565 layers the plugin and audio buffers can hold.
 *
 * Every figure is the mean of back-to-back runs over a fixed window, so a
 * call that only queues work (the LCD DMA) is timed at the rate it can be
 * sustained.  The cost of one LCD update started with the DMA idle is timed
 * separately where a microsecond timer exists.
 *
 * Results go to the screen and to ROCKBOX_DIR/render_bench.txt.
 */

#include "plugin.h"
#include "lib/helper.h"

/* The finest free-running timer reachable from a plugin.  Plugins do not see
   the SoC headers, so the register is named here (USEC_TIMER is TECNT on the
   S5L8702, see firmware/export/s5l87xx.h). */
#if CONFIG_CPU == S5L8702 || CONFIG_CPU == S5L8720
#define NOW()       (*(volatile unsigned long *)0x3C7000B4)   /* TECNT */
#define TIMER_NAME  "TECNT, 1 us"
#define WINDOW_US   300000ul
#else
#define NOW()       ((unsigned long)*rb->current_tick * (1000000ul / HZ))
#define TICK_TIMED
#define TIMER_NAME  "kernel tick, 10 ms"
#define WINDOW_US   1000000ul
#endif

#ifdef HAVE_ADJUSTABLE_CPU_FREQ
#define NPHASES 2
#else
#define NPHASES 1
#endif

#define FS_PIXELS   (LCD_WIDTH * LCD_HEIGHT)
#define FS_BYTES    (FS_PIXELS * (int)sizeof(fb_data))
#define SMALL_BM    64
#define ALPHA_BYTES(w, h)   ((((w) + 1) / 2) * (h))
#define SCROLL_PX   4

#define MAX_LINES   128
#define LINE_LEN    64

static char lines[MAX_LINES][LINE_LEN];
static int nlines;

static fb_data *buf_a, *buf_b, *fb;
static int fb_stride;
static struct bitmap bm_full, bm_small;
static unsigned alpha8 = 128;   /* 0..256 */
static unsigned alpha5 = 16;    /* 0..32 */
static int font_h, text_lines;
static const char *phase_name = "";

static const unsigned char text_str[] =
    "The quick brown fox jumps over the lazy dog 0123456789 ABCDEFGHIJKLMN";

static void say(const char *fmt, ...) ATTRIBUTE_PRINTF(1, 2);
static void say(const char *fmt, ...)
{
    va_list ap;
    if (nlines >= MAX_LINES)
        return;
    va_start(ap, fmt);
    rb->vsnprintf(lines[nlines++], LINE_LEN, fmt, ap);
    va_end(ap);
}

static void running(const char *what)
{
    rb->lcd_set_drawmode(DRMODE_SOLID);
    rb->lcd_set_foreground(LCD_WHITE);
    rb->lcd_set_background(LCD_BLACK);
    rb->lcd_clear_display();
    rb->lcd_putsxy(4, 4, "render_bench running...");
    rb->lcd_putsxy(4, 4 + font_h, phase_name);
    rb->lcd_putsxy(4, 4 + 2 * font_h, what);
    rb->lcd_update();
}

/* Runs fn back to back for at least WINDOW_US and min_n calls.
   Returns nanoseconds per call. */
static unsigned long bench(void (*fn)(void), unsigned long min_n)
{
    unsigned long n = 0, t0, el;
#ifdef TICK_TIMED
    rb->sleep(0);   /* start on a tick edge */
#endif
    t0 = NOW();
    do {
        fn();
        n++;
        el = NOW() - t0;
    } while (el < WINDOW_US || n < min_n);
    return (unsigned long)((unsigned long long)el * 1000 / n);
}

static void report(const char *name, unsigned long ns, bool fps)
{
    unsigned long us10 = (ns + 50) / 100;
    if (fps && ns)
    {
        unsigned long fps10 = (unsigned long)(10000000000ull / ns);
        say("%s: %lu.%lu us = %lu.%lu fps", name, us10 / 10, us10 % 10,
            fps10 / 10, fps10 % 10);
    }
    else
        say("%s: %lu.%lu us", name, us10 / 10, us10 % 10);
}

static void run(const char *name, void (*fn)(void), bool fps)
{
    running(name);
    report(name, bench(fn, 3), fps);
}

static void cpu_line(const char *when)
{
#if (CONFIG_PLATFORM & PLATFORM_NATIVE)
    say("CPU %s: %ld MHz", when, *rb->cpu_frequency / 1000000);
#else
    say("CPU %s: n/a (simulator)", when);
#endif
}

/* ---- 1, 2: LCD updates ---- */
static void t_update(void)     { rb->lcd_update(); }
static void t_update_strip(void)
{
    rb->lcd_update_rect(0, (LCD_HEIGHT - 24) / 2, LCD_WIDTH, 24);
}
static void t_update_quarter(void)
{
    rb->lcd_update_rect(LCD_WIDTH / 4, LCD_HEIGHT / 4,
                        LCD_WIDTH / 2, LCD_HEIGHT / 2);
}

/* ---- 3: framebuffer fills ---- */
static void t_fillrect(void)   { rb->lcd_fillrect(0, 0, LCD_WIDTH, LCD_HEIGHT); }
static void t_clear(void)      { rb->lcd_clear_display(); }

/* ---- 4: blits ---- */
static void t_lcd_bitmap(void)
{
    rb->lcd_bitmap(buf_a, 0, 0, LCD_WIDTH, LCD_HEIGHT);
}

static void t_memcpy_fb(void)
{
    if (fb_stride == LCD_WIDTH)
        rb->memcpy(fb, buf_a, FS_BYTES);
    else
    {
        for (int y = 0; y < LCD_HEIGHT; y++)
            rb->memcpy(fb + y * fb_stride, buf_a + y * LCD_WIDTH,
                       LCD_WIDTH * sizeof(fb_data));
    }
}

static void t_memcpy_ram(void) { rb->memcpy(buf_b, buf_a, FS_BYTES); }
static void t_memcpy_fb_update(void) { t_memcpy_fb(); rb->lcd_update(); }

/* ---- 5: crossfade buf_a over buf_b into the framebuffer ---- */

/* (a) per channel, per pixel, 8-bit alpha */
static void t_xfade_naive(void)
{
    const fb_data *a = buf_a, *b = buf_b;
    fb_data *d = fb;
    unsigned al = alpha8, ia = 256 - alpha8;
    for (int y = 0; y < LCD_HEIGHT; y++)
    {
        for (int x = 0; x < LCD_WIDTH; x++)
        {
            unsigned pa = a[x], pb = b[x];
            unsigned r = ((pa >> 11) * al + (pb >> 11) * ia) >> 8;
            unsigned g = (((pa >> 5) & 63) * al + ((pb >> 5) & 63) * ia) >> 8;
            unsigned c = ((pa & 31) * al + (pb & 31) * ia) >> 8;
            d[x] = (fb_data)((r << 11) | (g << 5) | c);
        }
        a += LCD_WIDTH;
        b += LCD_WIDTH;
        d += fb_stride;
    }
}

/* (b) 565 spread to 0x07E0F81F, one multiply per pixel, 16-bit accesses.
   The layout leaves 5 guard bits above each field, so alpha is 0..32. */
#define M_GRB   0x07E0F81Ful
static void t_xfade_packed1(void)
{
    const fb_data *a = buf_a, *b = buf_b;
    fb_data *d = fb;
    uint32_t al = alpha5;
    for (int y = 0; y < LCD_HEIGHT; y++)
    {
        for (int x = 0; x < LCD_WIDTH; x++)
        {
            uint32_t pa = a[x], pb = b[x];
            pa = (pa | (pa << 16)) & M_GRB;
            pb = (pb | (pb << 16)) & M_GRB;
            uint32_t r = ((((pa - pb) * al) >> 5) + pb) & M_GRB;
            d[x] = (fb_data)(r | (r >> 16));
        }
        a += LCD_WIDTH;
        b += LCD_WIDTH;
        d += fb_stride;
    }
}

/* (c) two pixels per 32-bit word, no spreading: w & 0x07E0F81F holds
   B0 R0 G1 and (w >> 5) & 0x07C0F83F holds G0 B1 R1, each field with 5
   guard bits.  One multiply per pixel, 32-bit accesses, alpha 0..32. */
#define M_LO    0x07E0F81Ful
#define M_HI    0x07C0F83Ful
static void t_xfade_packed2(void)
{
    const uint32_t *a = (const uint32_t *)(const void *)buf_a;
    const uint32_t *b = (const uint32_t *)(const void *)buf_b;
    uint32_t *d = (uint32_t *)(void *)fb;
    uint32_t al = alpha5;
    for (int y = 0; y < LCD_HEIGHT; y++)
    {
        for (int x = 0; x < LCD_WIDTH / 2; x++)
        {
            uint32_t wa = a[x], wb = b[x];
            uint32_t la = wa & M_LO, lb = wb & M_LO;
            uint32_t ha = (wa >> 5) & M_HI, hb = (wb >> 5) & M_HI;
            la = ((((la - lb) * al) >> 5) + lb) & M_LO;
            ha = ((((ha - hb) * al) >> 5) + hb) & M_HI;
            d[x] = la | (ha << 5);
        }
        a += LCD_WIDTH / 2;
        b += LCD_WIDTH / 2;
        d += fb_stride / 2;
    }
}

static void t_xfade_naive_upd(void)   { t_xfade_naive();   rb->lcd_update(); }
static void t_xfade_packed1_upd(void) { t_xfade_packed1(); rb->lcd_update(); }
static void t_xfade_packed2_upd(void) { t_xfade_packed2(); rb->lcd_update(); }

/* ---- 6: core alpha bitmap path (lcd_bmp_part with an alpha channel) ---- */
#ifndef DISABLE_ALPHA_BITMAP
static void t_bmp_alpha_full(void)
{
    rb->lcd_bmp_part(&bm_full, 0, 0, 0, 0, LCD_WIDTH, LCD_HEIGHT);
}
static void t_bmp_alpha_small(void)
{
    rb->lcd_bmp_part(&bm_small, 0, 0, (LCD_WIDTH - SMALL_BM) / 2,
                     (LCD_HEIGHT - SMALL_BM) / 2, SMALL_BM, SMALL_BM);
}
#endif

/* ---- 7: vertical scroll ---- */
static void t_scroll(void)
{
    rb->memmove(fb, fb + SCROLL_PX * fb_stride,
                (LCD_HEIGHT - SCROLL_PX) * fb_stride * sizeof(fb_data));
}
static void t_scroll_upd(void) { t_scroll(); rb->lcd_update(); }

/* ---- 8: text ---- */
static void t_text(void)
{
    for (int i = 0; i < text_lines; i++)
        rb->lcd_putsxy(0, i * font_h, text_str);
}
static void t_text_upd(void) { t_text(); rb->lcd_update(); }

static void run_phase(int phase)
{
    char name[48];

    phase_name = phase ? "phase: boosted" : "phase: unboosted";
#ifdef HAVE_ADJUSTABLE_CPU_FREQ
    if (phase)
        rb->cpu_boost(true);
#endif
    rb->sleep(HZ / 10);

    say("%s", "");
    say("== %s ==", phase_name);
    cpu_line("at start");

    say("-- 1/2 LCD update (sustained, back to back) --");
    run("lcd_update 320x240", t_update, true);
#ifndef TICK_TIMED
    {
        /* One update with the previous DMA finished: CPU time to copy the
           framebuffer and queue the transfer. */
        unsigned long sum = 0;
        running("lcd_update from idle");
        for (int i = 0; i < 16; i++)
        {
            rb->sleep(2);
            unsigned long t0 = NOW();
            rb->lcd_update();
            sum += NOW() - t0;
        }
        report("lcd_update from idle DMA", sum * 1000 / 16, false);
    }
#else
    say("lcd_update from idle DMA: n/a (no us timer)");
#endif
    rb->snprintf(name, sizeof(name), "update_rect %dx24", LCD_WIDTH);
    run(name, t_update_strip, true);
    rb->snprintf(name, sizeof(name), "update_rect %dx%d",
                 LCD_WIDTH / 2, LCD_HEIGHT / 2);
    run(name, t_update_quarter, true);

    say("-- 3 fills (framebuffer only) --");
    rb->lcd_set_drawmode(DRMODE_SOLID);
    rb->lcd_set_foreground(LCD_RGBPACK(40, 80, 160));
    run("lcd_fillrect full", t_fillrect, false);
    run("lcd_clear_display", t_clear, false);

    say("-- 4 blits (no update) --");
    run("rb->lcd_bitmap full", t_lcd_bitmap, false);
    run("memcpy -> vp fb_ptr", t_memcpy_fb, false);
    run("memcpy RAM->RAM 150K", t_memcpy_ram, false);
    run("memcpy fb + lcd_update", t_memcpy_fb_update, true);

    say("-- 5 crossfade A,B -> fb --");
    run("a naive 8b: blend", t_xfade_naive, true);
    run("a naive 8b: +update", t_xfade_naive_upd, true);
    run("b 1px/mul 5b: blend", t_xfade_packed1, true);
    run("b 1px/mul 5b: +update", t_xfade_packed1_upd, true);
    run("c 2px/word 5b: blend", t_xfade_packed2, true);
    run("c 2px/word 5b: +update", t_xfade_packed2_upd, true);

    say("-- 6 lcd_bmp_part, 4-bit alpha --");
#ifndef DISABLE_ALPHA_BITMAP
    run("alpha bmp 320x240", t_bmp_alpha_full, true);
    run("alpha bmp 64x64", t_bmp_alpha_small, false);
#else
    say("n/a: DISABLE_ALPHA_BITMAP on this target");
#endif

    say("-- 7 scroll up %d px --", SCROLL_PX);
    run("memmove fb", t_scroll, false);
    run("memmove + lcd_update", t_scroll_upd, true);

    say("-- 8 text, UI font, %d lines x %dpx --", text_lines, font_h);
    rb->lcd_set_foreground(LCD_WHITE);
    rb->lcd_set_background(LCD_BLACK);
    run("putsxy full screen", t_text, true);
    run("putsxy + lcd_update", t_text_upd, true);

    cpu_line("at end");
#ifdef HAVE_ADJUSTABLE_CPU_FREQ
    if (phase)
        rb->cpu_boost(false);
#endif
}

static void say_layers(const char *name, size_t size)
{
    unsigned long l100 = (unsigned long)((unsigned long long)size * 100 / FS_BYTES);
    say("%s: %lu B = %lu.%02lu layers", name, (unsigned long)size,
        l100 / 100, l100 % 100);
}

/* Takes size bytes, 32-byte (cache line) aligned, from *p. */
static void *carve(unsigned char **p, size_t size)
{
    unsigned char *r = (unsigned char *)(((uintptr_t)*p + 31) & ~(uintptr_t)31);
    *p = r + size;
    return r;
}

static void fill_patterns(void)
{
    for (int y = 0; y < LCD_HEIGHT; y++)
        for (int x = 0; x < LCD_WIDTH; x++)
        {
            int r = x * 255 / LCD_WIDTH, g = y * 255 / LCD_HEIGHT;
            buf_a[y * LCD_WIDTH + x] = LCD_RGBPACK(r, g, 128);
            buf_b[y * LCD_WIDTH + x] = LCD_RGBPACK(255 - g, 128, 255 - r);
        }
}

static void setup_bitmap(struct bitmap *bm, unsigned char *data, int w, int h)
{
    fb_data *px = (fb_data *)(void *)data;
    bm->width = w;
    bm->height = h;
    bm->format = FORMAT_NATIVE;
    bm->maskdata = NULL;
    bm->alpha_offset = w * h * sizeof(fb_data);
    bm->data = data;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            px[y * w + x] = buf_b[y * LCD_WIDTH + x];
    /* 4-bit alpha, 0 opaque .. 15 transparent: 7 is about half */
    rb->memset(data + bm->alpha_offset, 0x77, ALPHA_BYTES(w, h));
}

static void write_file(void)
{
    int fd = rb->open(ROCKBOX_DIR "/render_bench.txt",
                      O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
    {
        say("cannot write " ROCKBOX_DIR "/render_bench.txt (%d)", fd);
        return;
    }
    for (int i = 0; i < nlines; i++)
        rb->fdprintf(fd, "%s\n", lines[i]);
    rb->close(fd);
}

static const char *list_name(int item, void *data, char *buf, size_t len)
{
    (void)data; (void)buf; (void)len;
    return lines[item];
}

enum plugin_status plugin_start(const void *parameter)
{
    size_t plugin_size, audio_size = 0;
    unsigned char *p, *audio_buf = NULL;
    const size_t need = 2 * FS_BYTES
        + FS_BYTES + ALPHA_BYTES(LCD_WIDTH, LCD_HEIGHT)
        + SMALL_BM * SMALL_BM * sizeof(fb_data)
        + ALPHA_BYTES(SMALL_BM, SMALL_BM) + 4 * 32;
    (void)parameter;

    backlight_force_on();
    rb->lcd_set_viewport(NULL);
    rb->lcd_setfont(FONT_UI);
    rb->lcd_getstringsize("Ag", NULL, &font_h);
    text_lines = LCD_HEIGHT / font_h;

    running("allocating");
    p = rb->plugin_get_buffer(&plugin_size);
    say("render_bench: " MODEL_NAME);
    say("LCD %dx%d, %d bpp, timer %s", LCD_WIDTH, LCD_HEIGHT, LCD_DEPTH,
        TIMER_NAME);
    say("each figure: mean over >= %lu ms of back-to-back calls",
        WINDOW_US / 1000);

    if (plugin_size < need)
    {
        rb->splash(HZ, "Plugin buffer too small: taking audio buffer, "
                       "playback stops");
        audio_buf = rb->plugin_get_audio_buffer(&audio_size);
        if (!audio_buf || audio_size < need)
        {
            rb->splash(HZ * 3, "Not enough memory for 2 screens + bitmaps");
            backlight_use_settings();
            return PLUGIN_ERROR;
        }
        p = audio_buf;
        say("buffers: audio buffer (plugin buffer too small)");
    }
    else
        say("buffers: plugin buffer");

    buf_a = carve(&p, FS_BYTES);
    buf_b = carve(&p, FS_BYTES);
    fill_patterns();
    setup_bitmap(&bm_full, carve(&p, FS_BYTES + ALPHA_BYTES(LCD_WIDTH, LCD_HEIGHT)),
                 LCD_WIDTH, LCD_HEIGHT);
    setup_bitmap(&bm_small, carve(&p, SMALL_BM * SMALL_BM * sizeof(fb_data)
                                      + ALPHA_BYTES(SMALL_BM, SMALL_BM)),
                 SMALL_BM, SMALL_BM);

    {
        struct viewport *vp = *(rb->screens[SCREEN_MAIN]->current_viewport);
        fb = vp->buffer->fb_ptr;
        fb_stride = vp->buffer->stride;
    }
    say("framebuffer: vp->buffer->fb_ptr, stride %d px", fb_stride);

    for (int phase = 0; phase < NPHASES; phase++)
        run_phase(phase);
#ifndef HAVE_ADJUSTABLE_CPU_FREQ
    say("boosted phase: n/a (no adjustable CPU frequency)");
#endif

    say("%s", "");
    say("== 9 memory (layer = %d B RGB565) ==", FS_BYTES);
    say_layers("plugin buffer", plugin_size);
    if (!audio_buf)
    {
        running("taking audio buffer: playback stops");
        rb->splash(HZ, "Taking audio buffer: playback stops");
        audio_buf = rb->plugin_get_audio_buffer(&audio_size);
    }
    if (audio_buf)
    {
        say_layers("audio buffer", audio_size);
        say("(audio buffer taken: playback was stopped)");
    }
    else
        say("audio buffer: not available");

    write_file();

    rb->lcd_set_foreground(LCD_WHITE);
    rb->lcd_set_background(LCD_BLACK);
    rb->lcd_clear_display();

    struct simplelist_info info;
    rb->simplelist_info_init(&info, "render_bench (MENU/SELECT exits)",
                             nlines, NULL);
    info.get_name = list_name;
    bool usb = rb->simplelist_show_list(&info);

    backlight_use_settings();
    return usb ? PLUGIN_USB_CONNECTED : PLUGIN_OK;
}
