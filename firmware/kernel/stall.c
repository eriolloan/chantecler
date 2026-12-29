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

/* The stall record (stall.h): the watch on the button queue's reader, and
   the note of where every thread stands once it has been away too long.

   The note is one line a thread:

     name  state  [@object <owner]  sp address[ pc address lr address]: callers

   state: R ready to run (R* had the CPU as the tick came), S asleep,
   B blocked for good, T blocked until a timeout, F frozen. Blocked, the
   object is the wait queue it stands in, a field of the mutex, semaphore
   or event queue (look the address up in the build's symbols), and the
   owner the thread that holds it or that a message was sent to. The
   callers are the return addresses on its stack, innermost first: the
   words that point into the code right after a call. A word a function
   left behind and never wrote over can be among them; the chain reads
   through it. tools/ipod6g/stalls.py names them all. */

#include "config.h"
#include <stdbool.h>
#include <stdint.h>
#include "system.h"
#include "kernel.h"
#include "panic.h"
#include "rbversion.h"
#include "stall.h"
#include "thread-internal.h"

#define STALL_TICKS     (15 * HZ)
#define STALL_CALLS     10      /* callers named on a thread's line */
#define STALL_CALLS_UI  24      /* on the main thread's: the interface's */

static struct
{
    bool on;                /* the interface is up */
    volatile bool waiting;  /* its thread is in the wait for a key */
    volatile long seen;     /* the tick it last came for one */
    bool noted;             /* the stall under way is on record */
    int over;               /* one that ended: the seconds it lasted */
} watch;

#ifdef SIMULATOR
/* --ctrl's `stall`: the button queue's reader kept from it that long, to
   see a record made (target/hosted/sdl/ctrl-sdl.c) */
volatile int sim_stall_ms;
#endif

/* The note is put together here and with no printf: the interrupt's stack
   is a kilobyte. */
static char note[3072];
static size_t note_len;

static void put_c(char c)
{
    if (note_len < sizeof(note))
        note[note_len++] = c;
}

static void put(const char *s)
{
    while (*s)
        put_c(*s++);
}

static void put_hex(uint32_t v)
{
    for (int i = 28; i >= 0; i -= 4)
        put_c("0123456789abcdef"[v >> i & 15]);
}

static void put_dec(unsigned long v)
{
    char d[12];
    int n = 0;
    do
        d[n++] = '0' + v % 10;
    while (v /= 10);
    while (n)
        put_c(d[--n]);
}

/* a thread's name is whatever its creator pointed at */
static void put_name(const char *s)
{
    int n = 0;
    for (; s && n < 10 && *s > ' ' && *s < 0x7f; n++)
        put_c(*s++);
    if (!n)
        put_c('?');
}

#if defined(CPU_ARM) && (CONFIG_PLATFORM & PLATFORM_NATIVE)
#define STALL_STACKS
extern const char _textstart[], _textend[], _irqstackend[];

static bool in_code(uint32_t a)
{
    return !(a & 3) && a >= (uint32_t)_textstart && a < (uint32_t)_textend;
}

/* a word of a stack that points into the code, right after a call */
static bool is_return(uint32_t a)
{
    if (!in_code(a - 4))
        return false;
    uint32_t i = ((const uint32_t *)a)[-1];
    return (i & 0x0f000000) == 0x0b000000       /* bl */
           || (i & 0xfe000000) == 0xfa000000    /* blx label */
           || (i & 0x0ffffff0) == 0x012fff30    /* blx reg */
           || (i & 0x0ffffff0) == 0x012fff10;   /* bx reg, lr set before */
}

static void put_calls(const struct thread_entry *t, uint32_t sp, int max)
{
    uintptr_t top = (uintptr_t)t->stack + t->stack_size;
    if ((sp & 3) || sp < (uintptr_t)t->stack || sp >= top)
        return;     /* no stack pointer of this thread's: not read through */
    put_c(':');
    for (const uint32_t *p = (const uint32_t *)sp; (uintptr_t)p < top && max; p++)
        if (is_return(*p))
        {
            put_c(' ');
            put_hex(*p);
            max--;
        }
}
#endif /* CPU_ARM, native */

static void stall_note(void)
{
    note_len = 0;
    put("*STALL* (" RBVERSION ") no key read for ");
    put_dec((current_tick - watch.seen) / HZ);
    put(" s, up ");
    put_dec(current_tick / HZ);
    put(" s\n");

#ifdef STALL_STACKS
    /* what the interrupt took the CPU from: its stack pointer and link
       register, the user mode's own while in the interrupt's mode, and
       where it was, the first word irq_handler() pushes */
    const struct thread_entry *cur = __running_self_entry();
    uint32_t live[2] = { 0, 0 }, cpsr;
    asm volatile ("mrs %0, cpsr" : "=r" (cpsr));
    if ((cpsr & 0x1f) == 0x12)
        asm volatile ("stmia %0, { sp, lr }^ \n nop" : : "r" (live) : "memory");
#endif

    for (unsigned int i = 0; i < MAXTHREADS; i++)
    {
        const struct thread_entry *t = __thread_slot_entry(i);
        if (t->state == STATE_KILLED || t->state >= THREAD_NUM_STATES)
            continue;
        put_name(t->name);
        put_c(' ');
        put_c("?RBSTF"[t->state]);
#ifdef STALL_STACKS
        bool had_cpu = t == cur && t->state == STATE_RUNNING && live[0];
        if (had_cpu)
            put_c('*');
#endif
        if (t->state == STATE_BLOCKED || t->state == STATE_BLOCKED_W_TMO)
        {
            put(" @");
            put_hex((uintptr_t)t->wqp);
#ifdef HAVE_PRIORITY_SCHEDULING
            if (t->blocker && t->blocker->thread)
            {
                put(" <");
                put_name(t->blocker->thread->name);
            }
#endif
        }
#ifdef STALL_STACKS
        uint32_t sp = had_cpu ? live[0] : t->context.sp;
        put(" sp ");
        put_hex(sp);
        if (had_cpu)
        {
            uint32_t pc = *(const uint32_t *)((uintptr_t)_irqstackend - 4);
            if (in_code(pc))
            {
                put(" pc ");
                put_hex(pc);
            }
            put(" lr ");
            put_hex(live[1]);
        }
        put_calls(t, sp, t->name == __main_thread_name ? STALL_CALLS_UI
                                                       : STALL_CALLS);
#endif
        put_c('\n');
    }
    panic_record_note(note, note_len);
}

void stall_watch(void)
{
    watch.seen = current_tick;
    watch.on = true;
}

void stall_keys(bool waiting)
{
#ifdef SIMULATOR
    if (waiting && sim_stall_ms)
    {
        int ms = sim_stall_ms;
        sim_stall_ms = 0;
        sleep(ms * HZ / 1000);
    }
#endif
    int level = disable_irq_save();
    if (watch.noted)
    {
        watch.noted = false;
        watch.over = MAX(1, (current_tick - watch.seen) / HZ);
    }
    watch.seen = current_tick;
    watch.waiting = waiting;
    restore_irq(level);
}

void stall_tick(void)
{
    if (!watch.on || watch.waiting || watch.noted
        || !TIME_AFTER(current_tick, watch.seen + STALL_TICKS))
        return;
    watch.noted = true;
    stall_note();
}

int stall_over(void)
{
    int s = watch.over;
    watch.over = 0;
    return s;
}
