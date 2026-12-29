/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2002 by wavey@wavey.org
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

#include "config.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include "panic.h"
#include "lcd.h"
#include "font.h"
#include "debug.h"
#include "led.h"
#include "power.h"
#include "system.h"
#include "logf.h"
#include "rbversion.h"

#ifdef HAVE_RB_BACKTRACE
#include "gcc_extensions.h"
#include "backtrace.h"
#endif

#if (defined(CPU_MIPS) && (CONFIG_PLATFORM & PLATFORM_NATIVE))
/* TODO: see comment above exception_dump in system-mips.c */
char panic_buf[128];
#else
static char panic_buf[128];
#endif

#ifdef HAVE_PANIC_RECORD
/* What the screen said, kept through the reset that follows: the section
   is neither loaded nor cleared at start, and the bootloader does not
   reach it. The cache is written back at each line, the screen may never
   finish. */
#define PANIC_RECORD_MAGIC 0x50524543       /* "PREC" */
static struct
{
    uint32_t magic, len, sum;
    char text[4096 - 12];
} precord
#if (CONFIG_PLATFORM & PLATFORM_NATIVE)
    __attribute__((section(".noinit")))
#endif
    ;

/* the first failure of a start is the one to read: a later one, met while
   drawing it, adds its lines after */
static bool record_open;
/* a note is in the record, not taken yet: a failure's lines go after it */
static bool record_noted;

static uint32_t record_sum(void)
{
    uint32_t s = 0x811c9dc5 ^ precord.len;  /* FNV-1a */
    for (uint32_t i = 0; i < precord.len; i++)
        s = (s ^ (unsigned char)precord.text[i]) * 0x01000193;
    return s;
}

void panic_record_begin(void)
{
    if (record_open)
        return;
    record_open = true;
    if (record_noted)
        return;
    precord.magic = 0;
    precord.len = 0;
}

static void record_seal(void)
{
    precord.sum = record_sum();
    precord.magic = PANIC_RECORD_MAGIC;
    commit_dcache_range(&precord, sizeof(precord));
}

static void record_line(const char *s)
{
    size_t room = sizeof(precord.text) - precord.len;
    size_t n = MIN(strlen(s), room);
    memcpy(precord.text + precord.len, s, n);
    precord.len += n;
    if (precord.len < sizeof(precord.text))
        precord.text[precord.len++] = '\n';
    record_seal();
}

void panic_record_note(const char *text, size_t len)
{
    if (record_open)
        return;
    precord.len = MIN(len, sizeof(precord.text));
    memcpy(precord.text, text, precord.len);
    record_seal();
    record_noted = true;
}

size_t panic_record_take(const char **text)
{
    bool ok = precord.magic == PANIC_RECORD_MAGIC
              && precord.len <= sizeof(precord.text) && precord.sum == record_sum();
    precord.magic = 0;
    record_noted = false;
    *text = precord.text;
    return ok ? precord.len : 0;
}
#else
static inline void record_line(const char *s) { (void)s; }
#endif

void panic_putsf(int x, unsigned *line, const char *fmt, ...)
{
    static char buf[64];    /* a stack may be what failed */
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    lcd_puts(x, (*line)++, buf);
    record_line(buf);
}

#define LINECHARS (LCD_WIDTH/SYSFONT_WIDTH) - 2

#if defined(CPU_ARM) && defined(HAVE_RB_BACKTRACE)
void panicf_f( const char *fmt, ...) USED_ATTR;

/* we wrap panicf() here with naked function to catch SP value */
void __attribute__((naked)) panicf( const char *fmt, ...)
{
    (void)fmt;
    asm volatile ("mov r4, sp \n"
                  "b panicf_f \n"
                 );
    while (1);
}

/*
 * "Dude. This is pretty fucked-up, right here."
 */
void panicf_f( const char *fmt, ...)
{
    int sp;

    asm volatile ("mov %[SP],r4 \n"
                  : [SP] "=r" (sp)
                 );

    int pc = (int)__builtin_return_address(0);
#elif defined(BACKTRACE_MIPSUNWINDER)
void panicf( const char *fmt, ... )
{
    /* NOTE: these are obtained by the backtrace lib */
    const int pc = 0;
    const int sp = 0;
#else
void panicf( const char *fmt, ...)
{
#endif
    va_list ap;

#if (CONFIG_PLATFORM & PLATFORM_NATIVE)
    /* Disable interrupts */
#if defined(CPU_ARM_CLASSIC)
    disable_interrupt(IRQ_FIQ_STATUS);
#else
    set_irq_level(DISABLE_INTERRUPTS);
#endif
#endif /* SIMULATOR */

    /* a panic met while drawing one: the first stays on screen, this one
       takes the last line, and nothing more is tried */
    static bool panicking;
    if (panicking)
    {
        unsigned last = LCD_HEIGHT / SYSFONT_HEIGHT - 1;
        va_start( ap, fmt );
        vsnprintf( panic_buf, sizeof(panic_buf), fmt, ap );
        va_end( ap );
        panic_putsf(0, &last, "again: %s", panic_buf);
        lcd_update();
        system_exception_wait();
        system_reboot();
        while (1);
    }
    panicking = true;

    panic_record_begin();
    va_start( ap, fmt );
    vsnprintf( panic_buf, sizeof(panic_buf), fmt, ap );
    va_end( ap );

    lcd_set_viewport(NULL);

    int y = 1;

#if LCD_DEPTH > 1
    lcd_set_backdrop(NULL);
    lcd_set_drawinfo(DRMODE_SOLID, LCD_BLACK, LCD_WHITE);
#endif

    lcd_clear_display();
    lcd_setfont(FONT_SYSFIXED);
    lcd_puts(1, y++, (unsigned char *) "*PANIC* (" RBVERSION ")");
    record_line("*PANIC* (" RBVERSION ")");
    record_line(panic_buf);
    {
        /* wrap panic line */
        int i, len = strlen(panic_buf);
        for (i=0; i<len; i+=LINECHARS) {
            unsigned char c = panic_buf[i+LINECHARS];
            panic_buf[i+LINECHARS] = 0;
            lcd_puts(1, y++, (unsigned char *)panic_buf+i);
            panic_buf[i+LINECHARS] = c;
        }
    }

#if defined(HAVE_RB_BACKTRACE)
    rb_backtrace(pc, sp, &y);
#endif
#ifdef ROCKBOX_HAS_LOGF
    logf_panic_dump(&y);
#endif

    lcd_update();
    DEBUGF("%s", panic_buf);

#ifdef is_thread_context
    /* both may take a lock, which an interrupt handler may not: from one,
       each was a panic of its own, and so on until the stack ran out */
    if (is_thread_context())
#endif
    {
#ifdef HAVE_ADJUSTABLE_CPU_FREQ
        if (cpu_boost_lock())
        {
            set_cpu_frequency(0);
            cpu_boost_unlock();
        }
#endif /* HAVE_ADJUSTABLE_CPU_FREQ */

#ifdef HAVE_ATA_POWER_OFF
        ide_power_enable(false);
#endif
    }

    system_exception_wait(); /* if this returns, try to reboot */
    system_reboot();
    while (1);       /* halt */
}
