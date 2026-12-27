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

/* The interface: home, the library, Now Playing and Settings, on a scene
   of sliding columns. The root menu loop hands it the screen
   (shell_screen); it hands it back for the core's own screens (the
   settings it does not draw) and comes back where it was. No file or
   plugin browser: the files are the computer's business.

   - Music columns from the real database: Artist / Album / Genre, then
     albums, then tracks (a genre goes straight to its tracks). Columns slide
     between fixed slots, the title slides at its own pace, the active
     column's selection sits on a fixed focus line and opens its row's
     margins; the passive column sits under a header block, on the active
     column's row grid, its labels flushed right and muted. Deeper levels
     drop the title: the artist / album name heads the screen, and an
     album's tracks run full width under its cover.
   - Settings: the System panel's settings, inline (switch, slider that
     captures the wheel, choice row, headers); its other rows open the
     core's screens.
   - Now Playing, opened by a long press on PLAY, staggered in. The wheel
     sets the volume (a ring over the cover), SELECT starts a lookup in the
     track (wheel, SELECT to jump, MENU to cancel), a held PREV / NEXT
     winds, a long SELECT brings the chips (shuffle, repeat and, for a
     podcast or an audiobook, the speed), a long PLAY the queue.
   - Podcasts: shows, then episodes; a long SELECT marks one played or
     unplayed again.
   - Album covers: a thumbnail on every album row, the cover over an
     album's tracks and in Now Playing. A background thread decodes each
     cover once into ROCKBOX_DIR/covers, then only reads it back.

   Every frame is drawn in full straight into the framebuffer: lcd_update()
   copies it out to the DMA buffer, so the next frame can be drawn while the
   LCD is still being fed. Frame times are logged per animation to
   ROCKBOX_DIR/frames.txt each time the interface hands the screen over,
   with a breakdown of every frame that came late.

   Colours, sizes and positions are the "Plat" theme of the Penpot mock-ups;
   the fonts are Red Hat Display converted with tools/convttf.

   It still calls the core through the plugin API's table (rb), as it did
   as a plugin. */

#include "plugin.h"
#include "cuesheet.h"
#include "root_menu.h"
#include "menus/exported_menus.h"
#include "shell/shell.h"
#include "shell/widgets.h"
#include "powermgmt.h"
#include "mv.h"
#include "timefuncs.h"
#include "fixedpoint.h"
#include "bitmaps/usb_dock.h"
#include "boot_art.h"
#include "button.h"
#include "storage.h"
#include "codec_thread.h"   /* the codec thread's priority, in the frame log */
#include "rolo.h"
#include "language.h"
#include "png_load.h"

const struct plugin_api *rb;    /* plugin.h's, for the core here */

/* the CPU idles at a quarter of its speed: a button keeps it up for a
   second, nothing more, so a cover fading in later was drawn at 54 MHz.
   Each thread holds its own boost: *up is its state. */
static void boost(bool *up, bool on)
{
#if defined(HAVE_ADJUSTABLE_CPU_FREQ) && !defined(SIMULATOR) && !defined(CPU_BOOST_LOGGING)
    if (*up != on)
    {
        *up = on;
        rb->cpu_boost(on);
    }
#else
    (void)up;
    (void)on;
#endif
}

/* home's labels sit in by their distance from the selection (a bell);
   off: one left edge, the text style alone marks the selection */
#define HOME_BELL   false
/* Now Playing's cover on home: true fills the panel's height and runs
   past its sides, cut at the panel's left edge; false sits it inside */
#define HOME_ART_FILL true

#define ROW_H       (met->row_h)
#define ROW_SEL_H   (met->row_sel_h)
#define ROW2_H      (met->row2_h)
#define ROW2_SEL_H  (met->row2_sel_h)
#define ROW_EDIT_H  40      /* size.list.row-editing */
#define HEADER_H    22      /* size.list.header */
#define TEXT_INSET  4       /* space.list.text-inset */
#define SEL_INDENT  8       /* extra left margin of the selected label */
#define FOCUS_Y     120     /* layout.focus.y */
#define HOME_X      24      /* layout.home.x */
#define ROOT_W      168
#define PASSIVE_X   (-48)   /* layout.passive.x */
#define ACTIVE_X    136     /* layout.active.x */
#define COL_W       168     /* layout.column.width */
#define COL_STEP    (ACTIVE_X - PASSIVE_X)
#define LIST_L      (HOME_X - TEXT_INSET)   /* every list's own margins */
#define LIST_R      (LCD_WIDTH - LIST_L)
#define TITLE_Y     20
#define TITLE_STEP  48      /* layout.title.step */
#define HDR_Y       (met->hdr_y)
#define HDR_Y2      24      /* deeper levels: no title, the name heads the block */
#define HDR_BAR_W   56      /* a wait's bar, after its name in the header */
#define LEAD_CUT    (met->lead_cut)
#define ART2_X      184     /* layout.art.l2.x */
#define ART2_Y      (-40)   /* layout.art.l2.y */
#define ART2_H      140
#define WIDE_FOCUS  168     /* levels 2+: one list under the header and cover */
#define SB_H        16      /* statusbar.height */
#define FADE_H      24      /* bg -> transparent band where lists get cut */
#define FADE_SOLID  2       /* its first rows wholly bg: the descenders of
                               a row cut by the status bar showed through */

#define T_LEVEL     260     /* ms, enter / leave a level */
#define T_NP_OPEN   300
#define T_NP_CLOSE  230
#define T_NP_STAGE  200     /* each staggered part of Now Playing */
#define T_QUEUE     260
#define T_EDIT      150
#define T_MORPH     320     /* home: an entry's label into its section's title */
#define HOME_STAGGER 22     /* ms between two rows leaving or entering home */
#define T_OPEN      170     /* selected row opening its margins */
#define T_VOL_SHOW  1200    /* volume gauge stays up after the last change */
#define T_VOL_FADE  300
#define T_SEEK_IDLE 3000    /* a lookup left alone jumps there */
#define SCROLL_TAU  75      /* ms, time constant of the list chasing its target */
#define HITCH_US    40000   /* a frame later than this gets its breakdown logged */

/* ---------- screen ---------- */
/* what home reads at start: library counts, podcasts, the resume track */
static unsigned long home_us[3];
static unsigned long resume_us[2];  /* resume_find worst: playlist, tags */
/* walks for the episodes or the books: over every file, over those found */
static unsigned fw_full, fw_cached;
/* the panels' walks, their slowest: one entry read, one walk's end
   (lists read again), the begin of a walk, and a slice's reads past
   the other kinds' files */
static unsigned long sw_entry_max, sw_done_max, sw_begin_max, sw_skip_max;

/* ---------- frame statistics ---------- */
#define MAX_SESSIONS 80
#define MAX_HITCHES  40
struct session {
    char what[16];
    int frames;
    unsigned long span_us, max_gap_us, draw_us, max_draw_us, art_max;
    int dec_frames;         /* frames drawn while a cover was being decoded */
    unsigned long node_max; /* the slowest node drawn, and its kind */
    int node_kind;
    unsigned long text_max, text_sum;   /* one text call, all of a frame's */
#ifdef HAVE_THREAD_CPU_TIME
    const char *cpu_name[3];            /* the threads that had the CPU most */
    unsigned char cpu_pct[3];
#endif
};
/* where the time went between two frames: the previous frame's draw and
   lcd_update, after it (a playback start, the yield to the other
   threads), then outside our code, input, per-frame update, get_time */
struct seg { unsigned long draw, lcd, after, outside, input, update, clock; };
#ifdef HAVE_THREAD_CPU_TIME
/* one lcd_update: its steps, and who had the CPU while it ran */
struct lcd_cpu {
    struct lcd_timing lt;
    const char *name[3];    /* the threads, ours and idle included, that ran most */
    unsigned long us[3];
    unsigned long irq_us;   /* all interrupt handlers */
};
#endif
struct hitch {
    int session, frame;
    unsigned long gap;
    struct seg s;
    unsigned long art;      /* covers drawn in the frame whose draw is reported */
    bool dec;               /* a cover was being decoded */
    int audio, pl_index;
    unsigned long elapsed;
    unsigned long buf_kb;   /* the audio buffer's fill: playback reads ahead */
#ifdef HAVE_THREAD_CPU_TIME
    const char *thief;      /* the thread other than ours that ran most in the gap */
    unsigned long thief_us;
    int codec_prio;         /* 16 as the interface; lower is ahead of it */
    struct lcd_cpu lc;      /* the lcd_update of the gap, broken down */
    unsigned long irq_total_us;         /* all interrupt handlers in the gap */
    unsigned long irq_top_us, irq_top_n;
    int irq_top;                        /* the source that took most of it */
    long cpu_hz;
#endif
    bool disk;              /* the drive was powered: on until its idle timeout, not a transfer */
};
static struct session sessions[MAX_SESSIONS];
static struct hitch hitches[MAX_HITCHES];
static int nsessions, nhitches;

/* the longest passes of the main loop since boot, animations or not: a
   freeze is one pass stuck in input handling or synchronous I/O, which
   the sessions above never see when the screen is at rest */
#define WD_US   100000ul    /* a pass longer than this is logged */
#define WD_N    10
static struct wd {
    unsigned long work_us, up_s;
    char what[24];              /* the last session label at the time: a
                                   copy, an enter's is rewritten by the next */
    int view, audio;
    bool np, tk, disk, dec;
    unsigned long buf_kb;
    struct seg s;               /* the pass cut up; input = handle + steps */
    unsigned long handle_us;    /* the buttons handled, alone */
    const char *watch;          /* the slowest watcher of the pass */
    unsigned long watch_us;
    long btn;                   /* the last button the pass handled */
    unsigned char woke;         /* the drive, down as the pass began: woken
                                   by the pass (1), by the loader (2) */
} wds[WD_N];
static int wd_count;
static bool wd_disk0;           /* the drive was powered as the pass began */
static int wd_wakes0;           /* the loader's wakes as the pass began */
/* the slowest watcher of the pass under way */
static const char *wd_ww_name;
static unsigned long wd_ww_us;

static void wd_watch(const char *name, unsigned long *t0)
{
    unsigned long now = NOW_US();
    if (now - *t0 > wd_ww_us)
    {
        wd_ww_us = now - *t0;
        wd_ww_name = name;
    }
    *t0 = now;
}
static struct session *cur_sess;
static unsigned long last_frame_us;
static bool art_decoding, dec_prev;     /* the loader is in a decode */
/* time spent drawing covers in the last two frames */
static unsigned long us_art, art_prev;
/* the slowest scene node of the frame being drawn */
static unsigned long node_worst_us;
static int node_worst_kind;
static const char *kind_name(int k);
static struct mp3entry *playing_id3(void);

/* a path's last part; the whole of it without a slash: a track being
   loaded has an empty path for a moment (a NULL + 1 crashed Now Playing
   in the simulator) */
static const char *leaf_name(const char *path)
{
    const char *sl = rb->strrchr(path, '/');
    return sl ? sl + 1 : path;
}

/* the pod/book panels walk every filename in the database: disk reads
   entry by entry even with the database in RAM, seconds when the drive
   is busy behind the streaming queue (3-6 s measured on device). Owed
   walks go a slice per pass (sw_step). */
#define OWE_POD  1u
#define OWE_BOOK 2u
static unsigned scans_owed;
/* the drive asked of the loader thread, for a read the loop owes
   (disk_up) or for the user who has just come back (disk_for_user), and
   how often each since boot; the simulator's has no power state */
#define DW_LOOP 1
#define DW_USER 2
#ifndef SIMULATOR
static unsigned char disk_wake_want;
#endif
static int disk_wakes[2];
/* from building a queue in silence to hearing it: the first buffering
   competes with whatever holds the disk (the boot update scan held it
   ~2 s on device before it learnt to pause) */
static long snd_req;        /* tick of the build; 0: nothing armed */
static int snd_n;
static unsigned long snd_last_ms, snd_max_ms;
static unsigned long launch_last_ms, launch_max_ms;     /* the queue made and started */
/* each start, the last ones kept: the last and the slowest alone do not
   tell a start from silence from one over a track, the drive up or down */
#define SND_KEPT 12
static struct snd_start {
    unsigned short up_s, ms, pass_ms;
    char how;               /* 'l'aunch, 'q'ueue made in the press, 'r'esume */
    bool over, disk;        /* a track played, the drive was up, as it began */
} snd_log[SND_KEPT], snd_now;

static void snd_arm(char how)
{
    snd_req = *rb->current_tick;
    snd_now.how = how;
    snd_now.up_s = snd_req / HZ;
    snd_now.over = rb->mixer_channel_status(PCM_MIXER_CHAN_PLAYBACK) == CHANNEL_PLAYING;
    snd_now.disk = storage_disk_is_active();
    launch_last_ms = 0;
}
static const char *pending_what = "idle";
static struct seg seg_prev, seg_cur;

static void session_mark(const char *what) { pending_what = what; }

#ifdef HAVE_THREAD_CPU_TIME
/* each thread's CPU time when the session began; [0] is the idle time */
static unsigned long cpu_snap[MAXTHREADS + 1];
/* and when the last frame began, and this one */
static unsigned long frame_cpu[MAXTHREADS + 1], now_cpu[MAXTHREADS + 1];
static unsigned long frame_irq_us[IRQ_SOURCES], frame_irq_n[IRQ_SOURCES];
static unsigned long now_irq_us[IRQ_SOURCES], now_irq_n[IRQ_SOURCES];
/* the CPU times when lcd_update began; the last frame's lcd_update, and
   this one's */
static unsigned long lcd_cpu0[MAXTHREADS + 1], lcd_irq0[IRQ_SOURCES];
static struct lcd_cpu lcd_prev, lcd_cur;

static const char *irq_name(int n)
{
    switch (n)
    {
        case 7:  return "timer32";
        case 8:  return "timer";
        case 16: return "dma0";
        case 17: return "dma1";
        case 19: return "usb";
        case 23: return "wheel";
        case 29: return "ata";
        case 44: return "mmc";
        default: return "irq";
    }
}

static void cpu_take(unsigned long *out)
{
    const char *name;
    for (int i = -1; i < MAXTHREADS; i++)
        out[i + 1] = thread_cpu_us(i, &name);
}

/* a frame begins: the end of the last frame's gap */
static void cpu_frame_start(void)
{
    cpu_take(now_cpu);
    rb->memcpy(now_irq_us, irq_us, sizeof now_irq_us);
    rb->memcpy(now_irq_n, irq_count, sizeof now_irq_n);
}

static void lcd_cpu_begin(void)
{
    cpu_take(lcd_cpu0);
    rb->memcpy(lcd_irq0, irq_us, sizeof lcd_irq0);
}

/* lcd_update is over, after us microseconds. Our own thread's time is
   only counted when it gives the CPU away: it is what the others left. */
static void lcd_cpu_end(unsigned long us)
{
    unsigned long d[MAXTHREADS + 1], others = 0;
    const char *names[MAXTHREADS + 1];
    int self = -1;
    for (int i = -1; i < MAXTHREADS; i++)
    {
        d[i + 1] = thread_cpu_us(i, &names[i + 1]) - lcd_cpu0[i + 1];
        if (names[i + 1] && !rb->strcmp(names[i + 1], "main"))
            self = i + 1;
        else
            others += d[i + 1];
    }
    if (self >= 0)
        d[self] = us > others ? us - others : 0;
    for (int k = 0; k < 3; k++)
    {
        int best = -1;
        for (int i = 0; i <= MAXTHREADS; i++)
            if (names[i] && d[i] && (best < 0 || d[i] > d[best]))
                best = i;
        lcd_cur.name[k] = best < 0 ? NULL : names[best];
        lcd_cur.us[k] = best < 0 ? 0 : d[best];
        if (best >= 0)
            d[best] = 0;
    }
    lcd_cur.irq_us = 0;
    for (int i = 0; i < IRQ_SOURCES; i++)
        lcd_cur.irq_us += irq_us[i] - lcd_irq0[i];
    lcd_cur.lt = lcd_timing;
}

/* the thread, ours and the idle time aside, that ran most between the
   last frame's start and this one's */
static void cpu_thief(struct hitch *h)
{
    h->thief = NULL;
    h->thief_us = 0;
    for (int i = 0; i < MAXTHREADS; i++)
    {
        const char *name;
        thread_cpu_us(i, &name);
        unsigned long us = now_cpu[i + 1] - frame_cpu[i + 1];
        if (name && us > h->thief_us && rb->strcmp(name, "main"))
        {
            h->thief = name;
            h->thief_us = us;
        }
    }
    h->codec_prio = codec_thread_get_priority();
    h->irq_total_us = h->irq_top_us = h->irq_top_n = 0;
    h->irq_top = -1;
    for (int i = 0; i < IRQ_SOURCES; i++)
    {
        unsigned long us = now_irq_us[i] - frame_irq_us[i];
        h->irq_total_us += us;
        if (us > h->irq_top_us)
        {
            h->irq_top = i;
            h->irq_top_us = us;
            h->irq_top_n = now_irq_n[i] - frame_irq_n[i];
        }
    }
    h->cpu_hz = cpu_frequency;
}

/* the session's three biggest CPU users, in percent of its time */
static void cpu_rank(struct session *s)
{
    unsigned long now[MAXTHREADS + 1], total = 0;
    const char *names[MAXTHREADS + 1];
    for (int i = -1; i < MAXTHREADS; i++)
    {
        now[i + 1] = thread_cpu_us(i, &names[i + 1]) - cpu_snap[i + 1];
        total += now[i + 1];
    }
    for (int k = 0; k < 3; k++)
    {
        int best = -1;
        for (int i = 0; i <= MAXTHREADS; i++)
            if (names[i] && now[i] && (best < 0 || now[i] > now[best]))
                best = i;
        s->cpu_name[k] = best < 0 ? NULL : names[best];
        s->cpu_pct[k] = best < 0 || !total ? 0 : (unsigned char)(100ull * now[best] / total);
        if (best >= 0)
            now[best] = 0;
    }
}
#endif

static void session_frame(unsigned long start_us, unsigned long draw_us)
{
    if (!cur_sess)
    {
        if (nsessions >= MAX_SESSIONS)
        {
            rb->memmove(sessions, sessions + 1, sizeof(sessions[0]) * (MAX_SESSIONS - 1));
            nsessions--;
        }
        cur_sess = &sessions[nsessions++];
        rb->memset(cur_sess, 0, sizeof(*cur_sess));
        rb->strlcpy(cur_sess->what, pending_what, sizeof(cur_sess->what));
#ifdef HAVE_THREAD_CPU_TIME
        cpu_take(cpu_snap);
#endif
    }
    else
    {
        unsigned long gap = start_us - last_frame_us;
        cur_sess->span_us += gap;
        if (gap > cur_sess->max_gap_us)
            cur_sess->max_gap_us = gap;
        if (gap > HITCH_US && nhitches < MAX_HITCHES)
        {
            struct hitch *h = &hitches[nhitches++];
            h->session = nsessions - 1;
            h->frame = cur_sess->frames;
            h->gap = gap;
            h->s = seg_cur;
            h->s.draw = seg_prev.draw;
            h->s.lcd = seg_prev.lcd;
            h->s.after = seg_prev.after;
            h->audio = rb->audio_status();
            h->pl_index = rb->playlist_get_display_index();
            h->art = art_prev;
            h->dec = dec_prev;
            struct mp3entry *id3 = playing_id3();
            h->elapsed = id3 ? id3->elapsed : 0;
            h->buf_kb = buf_used_peek() / 1024;
            h->disk = storage_disk_is_active();
#ifdef HAVE_THREAD_CPU_TIME
            cpu_thief(h);
            h->lc = lcd_prev;
#endif
        }
    }
#ifdef HAVE_THREAD_CPU_TIME
    rb->memcpy(frame_cpu, now_cpu, sizeof frame_cpu);
    rb->memcpy(frame_irq_us, now_irq_us, sizeof frame_irq_us);
    rb->memcpy(frame_irq_n, now_irq_n, sizeof frame_irq_n);
#endif
    cur_sess->frames++;
    cur_sess->draw_us += draw_us;
    if (draw_us > cur_sess->max_draw_us)
        cur_sess->max_draw_us = draw_us;
    if (us_art > cur_sess->art_max)
        cur_sess->art_max = us_art;
    cur_sess->dec_frames += art_decoding;
    if (node_worst_us > cur_sess->node_max)
    {
        cur_sess->node_max = node_worst_us;
        cur_sess->node_kind = node_worst_kind;
    }
    cur_sess->text_max = MAX(cur_sess->text_max, text_max_us);
    cur_sess->text_sum = MAX(cur_sess->text_sum, text_sum_us);
    last_frame_us = start_us;
}

static void wd_note(unsigned long work_us, unsigned long handle_us,
                    long btn, int view, bool np, bool tk)
{
    wd_count++;
    int low = 0;
    for (int i = 1; i < WD_N; i++)
        if (wds[i].work_us < wds[low].work_us)
            low = i;
    if (work_us <= wds[low].work_us)
        return;
    struct wd *w = &wds[low];
    w->work_us = work_us;
    w->up_s = *rb->current_tick / HZ;
    rb->strlcpy(w->what, pending_what, sizeof(w->what));
    w->view = view;
    w->audio = rb->audio_status();
    w->np = np;
    w->tk = tk;
    w->disk = storage_disk_is_active();
    w->woke = !w->disk || wd_disk0 ? 0
              : disk_wakes[0] + disk_wakes[1] != wd_wakes0 ? 2 : 1;
    w->dec = art_decoding;
    w->buf_kb = buf_used_peek() / 1024;
    w->s = seg_cur;
    w->s.draw = seg_prev.draw;
    w->s.lcd = seg_prev.lcd;
    w->s.after = seg_prev.after;
    w->handle_us = handle_us;
    w->watch = wd_ww_name;
    w->watch_us = wd_ww_us;
    w->btn = btn;
}

static void session_end(void)
{
    if (!cur_sess)
        return;
#ifdef HAVE_THREAD_CPU_TIME
    cpu_rank(cur_sess);
#endif
    if (cur_sess->frames < 2)
    {
        nsessions--;        /* a single redraw is not an animation */
        while (nhitches > 0 && hitches[nhitches - 1].session >= nsessions)
            nhitches--;
    }
    cur_sess = NULL;
    pending_what = "idle";  /* its label is spent */
}

#define MS(us) (us) / 1000, (us) / 100 % 10
static void art_log(int fd);
static void budget_log(int fd, int resets);
static void write_log(void)
{
    int fd = rb->open(ROCKBOX_DIR "/frames.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    rb->fdprintf(fd, "frame log v1 (%s)\n", fonts_missing ?
                 "FONTS MISSING, UI font used" : "Red Hat Display");
    rb->fdprintf(fd, "#  what           frames  span_ms  fps   max_gap_ms  draw_avg_ms  draw_max_ms  art_max_ms  decoding  slowest_node  text: one_call frame  cpu\n");
    for (int i = 0; i < nsessions; i++)
    {
        struct session *s = &sessions[i];
        int gaps = s->frames - 1;
        unsigned long fps10 = s->span_us ? (unsigned long)(10000000ull * gaps / s->span_us) : 0;
        unsigned long avg = s->draw_us / s->frames;
        rb->fdprintf(fd, "%-2d %-14s %6d %8lu %3lu.%lu %8lu.%lu %9lu.%lu %10lu.%lu %8lu.%lu %9d  %s %lu.%lu  %lu.%lu %lu.%lu",
                     i, s->what, s->frames, s->span_us / 1000, fps10 / 10, fps10 % 10,
                     MS(s->max_gap_us), MS(avg), MS(s->max_draw_us), MS(s->art_max),
                     s->dec_frames, kind_name(s->node_kind), MS(s->node_max),
                     MS(s->text_max), MS(s->text_sum));
#ifdef HAVE_THREAD_CPU_TIME
        for (int k = 0; k < 3 && s->cpu_name[k]; k++)
            rb->fdprintf(fd, "  %s %d%%", s->cpu_name[k], s->cpu_pct[k]);
#endif
        rb->fdprintf(fd, "\n");
    }
    rb->fdprintf(fd, "\nlate frames (gap > %d ms), ms: gap = draw + lcd_update + after + outside + input + update + get_time\n",
                 HITCH_US / 1000);
    for (int i = 0; i < nhitches; i++)
    {
        struct hitch *h = &hitches[i];
        rb->fdprintf(fd, "#%d frame %d: %lu.%lu = %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu"
                         "  audio %x, track %d at %lu.%lus, covers %lu.%lu%s, buffer %lu/%lu MB%s",
                     h->session, h->frame, MS(h->gap), MS(h->s.draw), MS(h->s.lcd), MS(h->s.after),
                     MS(h->s.outside), MS(h->s.input), MS(h->s.update), MS(h->s.clock),
                     h->audio, h->pl_index, h->elapsed / 1000, h->elapsed / 100 % 10,
                     MS(h->art), h->dec ? ", decoding" : "",
                     h->buf_kb / 1024, (unsigned long)(buf_length() / (1024 * 1024)),
                     h->disk ? ", drive on" : "");
#ifdef HAVE_THREAD_CPU_TIME
        if (h->thief)
            rb->fdprintf(fd, ", %s ran %lu.%lu, codec priority %d",
                         h->thief, MS(h->thief_us), h->codec_prio);
        const struct lcd_timing *lt = &h->lc.lt;
        rb->fdprintf(fd, "\n    lcd: lock %lu.%lu, copy %lu.%lu, wait %lu.%lu (transfer %lu.%lu old",
                     MS(lt->lock_us), MS(lt->copy_us), MS(lt->wait_us), MS(lt->age_us));
        if (lt->hw_us)
            rb->fdprintf(fd, ", ended %lu.%lu after queuing, irq %lu.%lu later)",
                         MS(lt->hw_us), MS(lt->lag_us));
        else
            rb->fdprintf(fd, ", not seen ending, irq lag %lu.%lu)", MS(lt->lag_us));
        rb->fdprintf(fd, ", setup %lu.%lu, mode %lu.%lu, queue %lu.%lu, unlock %lu.%lu",
                     MS(lt->setup_us), MS(lt->mode_us), MS(lt->queue_us),
                     MS(lt->unlock_us));
        rb->fdprintf(fd, "\n    during lcd_update:");
        for (int k = 0; k < 3 && h->lc.name[k]; k++)
            rb->fdprintf(fd, "%s %s %lu.%lu", k ? "," : "", h->lc.name[k], MS(h->lc.us[k]));
        rb->fdprintf(fd, "; interrupts %lu.%lu", MS(h->lc.irq_us));
        rb->fdprintf(fd, "\n    gap interrupts %lu.%lu", MS(h->irq_total_us));
        if (h->irq_top >= 0)
            rb->fdprintf(fd, " (%s %d: %lu.%lu in %lu)", irq_name(h->irq_top), h->irq_top,
                         MS(h->irq_top_us), h->irq_top_n);
        rb->fdprintf(fd, ", cpu %ld MHz", h->cpu_hz / 1000000);
#endif
        rb->fdprintf(fd, "\n");
    }
    if (!nhitches)
        rb->fdprintf(fd, "none\n");
    rb->fdprintf(fd, "\nfreezes (one loop pass > %lu ms, input included): %d since boot\n",
                 WD_US / 1000, wd_count);
    for (int i = 0; i < WD_N; i++)
    {
        struct wd *w = &wds[i];
        if (!w->work_us)
            continue;
        rb->fdprintf(fd, "up=%lus %lu.%lu ms after \"%s\", view %d%s%s, audio %x, buffer %lu MB%s%s\n",
                     w->up_s, MS(w->work_us), w->what, w->view,
                     w->np ? ", NP" : "", w->tk ? ", transition" : "",
                     w->audio, w->buf_kb / 1024,
                     w->woke == 2 ? ", drive woken by the loader during the pass"
                     : w->woke ? ", drive woken by the pass" : w->disk ? ", drive on" : "",
                     w->dec ? ", decoding" : "");
        rb->fdprintf(fd, "    handle %lu.%lu, steps %lu.%lu, update %lu.%lu, clock %lu.%lu, draw %lu.%lu, lcd %lu.%lu, after %lu.%lu",
                     MS(w->handle_us), MS(w->s.input - w->handle_us),
                     MS(w->s.update), MS(w->s.clock),
                     MS(w->s.draw), MS(w->s.lcd), MS(w->s.after));
        if (w->watch)
            rb->fdprintf(fd, "; slowest watcher %s %lu.%lu", w->watch, MS(w->watch_us));
        if (w->btn)
            rb->fdprintf(fd, "; btn %lx", (unsigned long)w->btn);
        rb->fdprintf(fd, "\n");
    }
    art_log(fd);
    rb->fdprintf(fd, "home: library counts %lu.%lu ms, podcasts %lu.%lu ms, resume %lu.%lu ms (playlist %lu.%lu, tags %lu.%lu worst)\n",
                 MS(home_us[0]), MS(home_us[1]), MS(home_us[2]),
                 MS(resume_us[0]), MS(resume_us[1]));
    rb->fdprintf(fd, "walks (podcasts, books): %u over every file, %u over those found\n",
                 fw_full, fw_cached);
    rb->fdprintf(fd, "walk slowest: entry %lu.%lu ms, end %lu.%lu ms, begin %lu.%lu ms\n",
                 MS(sw_entry_max), MS(sw_done_max), MS(sw_begin_max));
    unsigned long cmds = 0, cmd_avg = 0, cmd_max = 0, cmd_yields = 0;
#ifdef SIMULATOR
    int wakes = 0, resets = 0;
#else
    int wakes = ata_wake_count(), resets = ata_reset_count();
    ata_command_stats(&cmds, &cmd_avg, &cmd_max, &cmd_yields);
#endif
    rb->fdprintf(fd, "walk slowest read past other files: %lu.%lu ms\n", MS(sw_skip_max));
    rb->fdprintf(fd, "drive: %d wakes since boot (by the loader: %d for the loop, %d as the "
                 "user came back), last %d ms; %d error resets\n",
                 wakes, disk_wakes[DW_LOOP - 1], disk_wakes[DW_USER - 1],
                 (int)(storage_spinup_time() * (1000 / HZ)), resets);
    rb->fdprintf(fd, "drive commands: %lu, %lu.%lu ms each on average, %lu.%lu ms at most; "
                 "%lu yields waiting for the drive past the 2 ms polled on the spot\n",
                 cmds, MS(cmd_avg), MS(cmd_max), cmd_yields);
    budget_log(fd, resets);
#ifndef SIMULATOR
    /* who answered the plugs so far, this one's still under way */
    usb_handover_log(fd);
#endif
    rb->close(fd);
}

/* ---------- data ---------- */
enum colkind { K_ROOT, K_ARTISTS, K_ALBUMS, K_GENRES, K_TRACKS, K_PANEL, K_QUEUE,
               K_HOME, K_SOON, K_SETS, K_SHOWS, K_EPISODES, K_PLAYLISTS, K_PLTRACKS,
               K_BOOKS, K_CHAPTERS, K_MENU, K_LANGS };

struct item {
    const char *name;
    const char *sub;        /* second, muted line: artist, album */
    const char *file;       /* tracks */
    int32_t seek;           /* tag file position, for filters */
    int sort;
    uint32_t key;           /* albums, shows: their cover */
    union {
        /* episodes, chapters: length and resume position; books: time
           left and length; ms */
        struct { int32_t len, at; };
        /* playlists: the second track, whose cover is under the first's */
        struct { const char *file2; uint32_t key2; };
    };
    int32_t idx;            /* episodes: their database entry; chapters:
                               when heard last, INT32_MIN never */
    short fit_w, fit_len;   /* cached ellipsis for the last width and weight,
                               and fonts (FIT_KEY) */
    short sfit_w, sfit_len; /* the same for the second line */
};

struct arena { char *base; size_t size, items_used, str_used; };

struct column {
    enum colkind kind;
    struct item *items;
    int count;
    int sel;                /* target row */
    int pos;                /* animated row position, 1/256 */
    /* the selected row opens its margins over time, the previous one
       closes: both run on the clock, not on the list's position */
    int open_row, close_row;
    struct tween open_tw, close_tw;     /* 0..256, linear: see row_open */
    bool two;               /* rows carry a second line */
    int filt_tag[2];
    int32_t filt_seek[2];
    int nfilt;
    const char *gpat;       /* a merged genre's raw strings, '|'-joined */
    uint32_t show;          /* episodes: their show's key, 0: those under way;
                               chapters: their book's */
    const char *title, *author;     /* chapters: their book's */
    struct arena *ar;
    struct pstate *ps;      /* a settings panel's rows */
    bool pick;              /* playlists: Add to Playlist's, to choose one */
    bool recent;            /* albums: Music › Recent's */
    bool review;            /* tracks: Add Tracks' selection, under review */
    bool stale;             /* its load deferred while the database worked */
};

/* header block: a name (2 lines max), a detail line and a count */
struct header {
    int font;
    char ctx[2][64];
    int lines;
    char sub[64];
    char count[80];
    bool hot;               /* the count is of rows checked: in the accent */
    bool busy;              /* the count names a work under way: */
    int wait;               /* its bar, db_progress()'s */
    bool apart;             /* Add Tracks': the count is a node of its own,
                               the one line that stays across its levels */
};

/* four of lists, and a context menu one deeper than the last */
#define MAX_LEVELS 5
static struct column cols[MAX_LEVELS];
static struct arena arenas[MAX_LEVELS];
static struct header hdrs[MAX_LEVELS];
static int depth;           /* current level */
static bool cols_busy;      /* a column is being loaded: no art prefetch */
static bool np_open;        /* Now Playing, target state */

static struct item root_items[] = {
    { .name = "Artist" }, { .name = "Album" }, { .name = "Genre" }, { .name = "Recent" },
};
static const char *const root_ctx[] = { "by artist", "by album", "by genre",
                                        "recently played" };

/* ---------- context menus ---------- */
/* A long SELECT on a list's row opens its menu as one level more: the
   list goes passive on the left, the menu is the active column, its row
   on the focus line; MENU closes it. Up next has the same over Now
   Playing. A row's action is its item's sort. */
enum { MA_SEP, MA_NEXT, MA_QUEUE, MA_INFO, MA_PLAYED, MA_CHAPTERS, MA_FINISHED,
       MA_REMOVE, MA_MOVE, MA_RESHUFFLE, MA_PAUSE, MA_RATING, MA_ADDPL, MA_RENAME,
       MA_PLMOVE, MA_DELETE, MA_CANCEL, MA_DELETE_OK, MA_SAVEPL, MA_PLREMOVE,
       MA_PLREMOVE_OK, MA_REMOVE_OK, MA_PREVQ_OK, MA_REBUILD_OK, MA_SHOW_PLAYED,
       MA_SHOW_UNPLAYED, MA_SHOW_PLAYED_OK, MA_SHOW_UNPLAYED_OK,
       /* rows checked: this one on, this one off, up to this one, all,
          none */
       MA_SELECT, MA_DESELECT, MA_SELTO, MA_SELALL, MA_SELNONE,
       /* Add Tracks: opened, its tracks added, its selection listed,
          dropped and the drop confirmed; Up next's Add to Playlist, and
          the playlist chosen */
       MA_ADDT, MA_ADDT_OK, MA_REVIEW, MA_ADDT_DROP, MA_ADDT_DROP_OK,
       MA_QADDPL, MA_QADDTO };
#define MENU_MAX    12
#define MENU_SEP_H  9
static struct item menu_items[MENU_MAX];    /* the browser's menu */
static struct item qm_items[MENU_MAX];      /* Up next's */
static struct column qmcol;
static bool qm_open;        /* Up next's menu, target state */
static int qm_p;            /* 0..256, how far it is open, linear */
static int qm_from;
static unsigned long qm_t0;
static int qm_k;            /* the Up next row it is for */
static int qm_ep = -1;      /* its episode's database entry, -1 none */
static bool qm_ep_done;     /* that episode counts as played */
/* a row lifted, in Up next, the playlists or a playlist's tracks: the wheel
   moves it among its list's rows from floor on, until dropped */
static struct {
    struct column *c;       /* its list; NULL: none lifted */
    int from, floor;
    void (*fill)(struct column *c, int k);  /* a row read before it moves */
} lift;
static bool rate_edit;      /* the wheel sets the playing track's rating */
static int rate_v;          /* 0..10, half stars */

/* ---------- home ---------- */
enum { H_NP, H_MUSIC, H_PODCASTS, H_BOOKS, H_PLAYLISTS, H_SETTINGS, H_COUNT };
static const char *const home_names[H_COUNT] = {
    "Now Playing", "Music", "Podcasts", "Audiobooks", "Playlists", "Settings",
};
static struct column hcol;              /* the home menu */
static struct item home_items[H_COUNT];
static int home_ent[H_COUNT];           /* row -> entry: Now Playing drops out
                                           when nothing plays nor can resume */
static bool home_on;                    /* home is the screen, target state */
static int section = H_MUSIC;           /* what the browser shows */
static bool resume_ok, resume_pending, resume_scan;
static char resume_path[MAX_PATH];
static uint32_t resume_key, resume_show;
static struct mp3entry resume_id3;     /* its tags, valid with resume_ok */
static int lib_albums, lib_artists, lib_tracks, n_playlists;
struct podpanel {
    bool any, in_prog;
    char show[52], ep[64], path[MAX_PATH];
    uint32_t key;
    int left_min, unread;
};
static struct podpanel pod;
/* the book heard last, for home's panel; left_other: what is left of its
   files but the one playing, which counts down live */
struct bookpanel {
    bool heard;
    int count;
    char title[52], path[MAX_PATH];
    uint32_t key;
    long left_other, left_file;
};
static struct bookpanel bk;
static char pod_art_path[MAX_PATH];     /* an episode of the show listed */
static const char *soon_ctx, *soon_count;   /* what an empty page says */
static bool soon_db;    /* Podcasts' or Audiobooks' list waits on the database */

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
#define PR_HEAD(l)      { P_HEADER, (l), NULL, 0, false }
#define PR_SET(l, f)    { P_SETTING, (l), NULL, offsetof(struct user_settings, f), false }
#define PR_LINK(l)      { P_LINK, (l), NULL, 0, false }
#define PR_INFO(t, id)  { P_INFO, -1, (t), (id), false }
static const struct prow sound_rows[] = {
    PR_LINK(LANG_EQUALIZER),
    { P_PANEL, -1, "Audio Effects", PANEL_FX, false },
    /* ReplayGain in one switch: replaygain_type's row */
    { P_SETTING, -1, "Normalize Volume", offsetof(struct user_settings, replaygain_settings.type), false },
    PR_HEAD(LANG_HEADPHONES),
    PR_SET(LANG_HEADPHONE_PLUG_RESUME, unplug_resume),
    PR_SET(LANG_VOLUME_LIMIT, volume_limit),
};
/* Sound's Audio Effects, a panel of its own; Volume Leveling is the
   compressor's settings at once, under its threshold's offset */
static const struct prow fx_rows[] = {
    { P_SETTING, -1, "Stereo Width", offsetof(struct user_settings, stereo_width), false },
    { P_SETTING, -1, "Surround", offsetof(struct user_settings, surround_enabled), false },
    { P_SETTING, -1, "Bass Depth", offsetof(struct user_settings, pbe), true },
    { P_SETTING, -1, "Ear Fatigue Reduction", offsetof(struct user_settings, afr_enabled), false },
    { P_SETTING, -1, "Volume Leveling",
      offsetof(struct user_settings, compressor_settings.threshold), true },
};
static const struct prow display_rows[] = {
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    PR_SET(LANG_BRIGHTNESS, brightness),
#endif
    PR_SET(LANG_BACKLIGHT, backlight_timeout),
    { P_SETTING, -1, "Scrolling Text", offsetof(struct user_settings, shell_scroll), false },
    PR_HEAD(LANG_SHELL_THEME),
    PR_SET(LANG_SHELL_STYLE, shell_theme),
    PR_SET(LANG_ACCENT_COLOUR, shell_accent),   /* the theme's own only */
    PR_SET(LANG_COLORWAY, shell_affiche_cw),
    PR_SET(LANG_COLORWAY, shell_ludique_cw),
    PR_SET(LANG_APPEARANCE, shell_appearance),
    PR_SET(LANG_DARK_FROM, shell_dark_from),    /* auto's only */
    PR_SET(LANG_LIGHT_FROM, shell_light_from),
};
static const struct prow general_rows[] = {
    PR_SET(LANG_POWEROFF_IDLE, poweroff),
#ifdef HAVE_HARDWARE_CLICK
    { P_SETTING, LANG_KEYCLICK_HARDWARE, "Wheel Clicks",
      offsetof(struct user_settings, keyclick_hardware), false },
#endif
    { P_HEADER, -1, "Collections", 0, false },
    PR_SET(LANG_TAGCACHE_AUTOUPDATE, tagcache_autoupdate),
    { P_ACTION, -1, "Update Library", ACT_UPDATE, false },
    { P_ACTION, -1, "Rebuild Library", ACT_REBUILD, false },
    { P_HEADER, -1, "System", 0, false },
    PR_LINK(LANG_TIME_MENU),
    PR_LINK(LANG_LANGUAGE),
#if BATTERY_CAPACITY_INC > 0
    { P_PANEL, -1, "Battery", PANEL_BATTERY, false },
#else
    PR_INFO("Battery", INFO_BATTERY),
#endif
    PR_INFO("Storage", INFO_STORAGE),
    PR_HEAD(LANG_ABOUT),
    PR_INFO("Version", INFO_VERSION),
    PR_LINK(LANG_LEGAL_NOTICES),
};
#if BATTERY_CAPACITY_INC > 0
/* General's Battery, a panel of its own, its charge under the title: the
   capacity a swapped battery needs for its level and time left to hold,
   shown once the switch says one is in */
static const struct prow battery_rows[] = {
    { P_SETTING, -1, "Bigger Battery Installed", OFF_BIG_BATT, false },
    { P_SETTING, LANG_BATTERY_CAPACITY, "Capacity",
      offsetof(struct user_settings, battery_capacity), false },
};
static bool big_batt;   /* the switch, read from the capacity on the way in */
#endif
/* the core's System screen, in its order: no rows, a core screen */
static const struct { int lang; const struct prow *rows; int n; } pcats[] = {
    { LANG_SOUND,       sound_rows,   ARRAYLEN(sound_rows) },
    { LANG_DISPLAY,     display_rows, ARRAYLEN(display_rows) },
    { LANG_GENERAL,     general_rows, ARRAYLEN(general_rows) },
};
#define NPCATS ((int)ARRAYLEN(pcats))
#define PROWS_MAX 16
static struct item pcat_items[NPCATS];
/* the categories' names, the core's strings: read again when a language
   loads, the old ones gone with the old language */
static void pcat_names(void)
{
    for (int i = 0; i < NPCATS; i++)
    {
        pcat_items[i].name = (const char *)rb->str(pcats[i].lang);
        pcat_items[i].fit_w = -1;
    }
}
/* a panel's rows, those shown, and their settings; a category's panel
   and Audio Effects, over it, each have theirs */
struct pstate {
    const struct prow *src;
    int nsrc;
    struct prow rows[PROWS_MAX];
    const struct settings_list *set[PROWS_MAX];
    struct item items[PROWS_MAX];
};
static struct pstate pst[2];
static bool editing;
static int edit_p;          /* 0..256, row opening while the slider has the wheel */
static struct tween tw_edit;    /* edit_p, sampled once a frame */

static void *arena_items(struct arena *a, size_t n)
{
    size_t need = n * sizeof(struct item);
    if (a->items_used + need + a->str_used > a->size)
        return NULL;
    void *p = a->base + a->items_used;
    a->items_used += need;
    return p;
}

static const char *arena_str(struct arena *a, const char *s)
{
    size_t n = rb->strlen(s) + 1;
    if (a->items_used + a->str_used + n > a->size)
        return NULL;
    a->str_used += n;
    char *d = a->base + a->size - a->str_used;
    rb->memcpy(d, s, n);
    return d;
}

static int cmp_name(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    return rb->strcasecmp(x->name, y->name);
}

static int cmp_track(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    if (x->sort != y->sort)
        return x->sort - y->sort;
    return rb->strcasecmp(x->name, y->name);
}

/* a genre's tracks: by artist and album, then in album order */
static int cmp_genre_track(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    int r = rb->strcasecmp(x->sub ? x->sub : "", y->sub ? y->sub : "");
    return r ? r : cmp_track(a, b);
}

static char tcs_buf[TAG_MAXLEN + 32];
static char fn_buf[MAX_PATH];
static char sub_buf[2 * TAG_MAXLEN + 8];
static uint32_t uniqbuf[8192];

/* one tag of the entry the search stands on; "<Untagged>" counts as none */
static bool entry_tag(struct tagcache_search *tcs, int tag, char *buf, long n)
{
    return tcs->idx_id >= 0 && rb->tagcache_retrieve(tcs, tcs->idx_id, tag, buf, n)
           && buf[0] && buf[0] != '<';
}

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
static void genres_merge(struct column *c)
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
static void add_filters(struct tagcache_search *tcs, const struct column *c)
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

/* unique tags point at no track, so the albums' artists come from a pass
   over the tracks: the first track found of each album names its artist */
static void album_artists(struct column *c)
{
    struct tagcache_search tcs;
    int left = c->count;
    if (!left || !rb->tagcache_search(&tcs, tag_title))
        return;
    /* a filtered list's tracks only: another artist's album of the same
       name must not name this one's artist (nor key its cover) */
    add_filters(&tcs, c);
    while (left && rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!entry_tag(&tcs, tag_album, fn_buf, sizeof(fn_buf)))
            continue;
        int lo = 0, hi = c->count - 1, k = -1;     /* the list is sorted by name */
        while (lo <= hi)
        {
            int m = (lo + hi) / 2, r = rb->strcasecmp(fn_buf, c->items[m].name);
            if (!r) { k = m; break; }
            if (r < 0) hi = m - 1; else lo = m + 1;
        }
        if (k < 0 || c->items[k].sub)
            continue;
        if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
            || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
            c->items[k].sub = arena_str(c->ar, sub_buf);
        if (!c->items[k].sub)
            c->items[k].sub = "";
        left--;
    }
    rb->tagcache_search_finish(&tcs);
}

static uint32_t name_key(const char *s);
static uint32_t album_key(const char *album, const char *artist);

/* items grow from the arena start, strings from its end */
static bool load_tags(struct column *c)
{
    static const int tag_of[] = {
        /* an artist is the one an album names (canonicalartist is the
           albumartist tag, the track's own artist where it is missing) */
        [K_ARTISTS] = tag_virt_canonicalartist, [K_ALBUMS] = tag_album,
        [K_GENRES] = tag_genre, [K_TRACKS] = tag_title,
    };
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    /* the second line: whose album, and for a genre's tracks which album;
       an artist's tracks, which only a menu loads, go album by album too */
    bool all_albums = c->kind == K_ALBUMS && !c->nfilt;
    bool genre_tracks = c->kind == K_TRACKS && c->nfilt
                        && (c->filt_tag[0] == tag_genre
                            || c->filt_tag[0] == tag_virt_canonicalartist);
    c->two = all_albums || genre_tracks;

    if (!rb->tagcache_search(&tcs, tag_of[c->kind]))
        return false;
    add_filters(&tcs, c);
    if (c->nfilt)
        rb->tagcache_search_set_uniqbuf(&tcs, uniqbuf, sizeof(uniqbuf));

    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        it->name = arena_str(a, tcs.result);
        it->seek = tcs.result_seek;
        if (c->kind == K_TRACKS)
        {
            long disc = rb->tagcache_get_numeric(&tcs, tag_discnumber);
            long trk = rb->tagcache_get_numeric(&tcs, tag_tracknumber);
            it->sort = (disc > 0 ? disc : 0) * 1000 + (trk > 0 ? trk : 0);
            if (rb->tagcache_retrieve(&tcs, tcs.idx_id, tag_filename, fn_buf, sizeof(fn_buf)))
            {
                it->file = arena_str(a, fn_buf);
                /* no title tag: the file's name, as Now Playing shows it */
                if (it->file && it->name && !rb->strcmp(it->name, UNTAGGED))
                    it->name = rb->strrchr(it->file, '/') + 1;
            }
        }
        if (genre_tracks)
        {
            /* the cover, keyed as a playlist's track keys it */
            if (entry_tag(&tcs, tag_album, fn_buf, sizeof(fn_buf)))
                it->key = album_key(fn_buf,
                    entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                    || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)) ? sub_buf : "");
            int n = entry_tag(&tcs, tag_artist, sub_buf, TAG_MAXLEN) ? (int)rb->strlen(sub_buf) : 0;
            if (n)
                n += rb->strlcpy(sub_buf + n, " \xc2\xb7 ", sizeof(sub_buf) - n);
            if (!entry_tag(&tcs, tag_album, sub_buf + n, sizeof(sub_buf) - n))
                sub_buf[n ? n - 4 : 0] = '\0';
            it->sub = arena_str(a, sub_buf);
        }
        if (!it->name || (c->kind == K_TRACKS && !it->file))
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        c->count++;
    }
    rb->tagcache_search_finish(&tcs);
    if (c->kind == K_GENRES)
        genres_merge(c);
    rb->qsort(c->items, c->count, sizeof(struct item),
              genre_tracks ? cmp_genre_track : c->kind == K_TRACKS ? cmp_track : cmp_name);
    if (c->kind == K_ALBUMS)
    {
        /* covers are keyed album and artist both: homonymous albums would
           otherwise share one cache slot, and one of their covers */
        album_artists(c);
        for (int i = 0; i < c->count; i++)
            c->items[i].key = album_key(c->items[i].name, c->items[i].sub);
    }
    return c->count > 0;
}

/* ---------- podcasts ---------- */
/* read as the core's Podcasts screen reads them: the database's files
   under /podcasts; a show is their album, else their folder; an episode is
   under way with a resume position, waiting when never played, and the
   playing one's position is live */
enum { EP_NEW, EP_PROG, EP_DONE };
struct epinfo { int state; long len, at, mtime, last; };
#define POD_SHOWS 64

static struct mp3entry *playing_id3(void);
static uint32_t track_key(const struct mp3entry *id3);

/* database paths carry a volume specifier (/<HDD0>/...), playback paths
   don't */
static const char *db_rel(const char *path)
{
#ifdef HAVE_MULTIVOLUME
    rb->path_strip_volume(path, &path, false);
#endif
    return path;
}

static bool is_episode(const char *path)
{
    return !rb->strncasecmp(db_rel(path), "/podcasts/", 10);
}

/* episodes marked played or unplayed this session: the database takes
   the writes when the disk next idles, reading it back before that gives
   the old state. The marks stand in until the episode plays again. */
#define EP_MARKS 512    /* a book's files, a show's episodes, all at once */
static struct { int idx; bool played; } ep_marks[EP_MARKS];
static int ep_nmarks;

static int ep_mark_find(int idx)
{
    for (int i = 0; i < MIN(ep_nmarks, EP_MARKS); i++)
        if (ep_marks[i].idx == idx)
            return i;
    return -1;
}

static void ep_read(struct tagcache_search *tcs, const char *path,
                    const struct mp3entry *cur, struct epinfo *e)
{
    long offset = rb->tagcache_get_numeric(tcs, tag_lastoffset);
    e->at = rb->tagcache_get_numeric(tcs, tag_lastelapsed);
    e->last = rb->tagcache_get_numeric(tcs, tag_lastplayed);
    e->mtime = rb->tagcache_get_numeric(tcs, tag_mtime);
    e->len = rb->tagcache_get_numeric(tcs, tag_length);
    bool live = cur && !rb->strcasecmp(db_rel(cur->path), db_rel(path));
    /* the playing episode marked played shows played while it plays on */
    bool marked = live && tcs->idx_id == rb->tagtree_marked_played();
    int m = ep_mark_find(tcs->idx_id);
    if (m >= 0 && live && !marked)
    {
        ep_marks[m].idx = -1;       /* heard again: playback has the say */
        m = -1;
    }
    if (m >= 0 || marked)
    {
        e->at = 0;
        e->state = marked || ep_marks[m].played ? EP_DONE : EP_NEW;
        return;
    }
    if (live)
    {
        e->at = cur->elapsed;
        offset = 1;             /* under way, even in its first second */
        e->last = LONG_MAX;
    }
    e->state = e->at > 0 || offset > 0 ? EP_PROG
             : rb->tagcache_get_numeric(tcs, tag_playcount) > 0 ? EP_DONE : EP_NEW;
}

/* the episodes' and the books' database entries and paths, as the last
   walk over every file found them: their lists, the panels' walks and
   the menus read just these, not past a whole music library between
   two episodes. (The RAM database left the paths on disk then: a read
   an entry, held up to 0.7 s behind the audio buffering on device; it
   keeps them now.) Good while the database keeps
   its size: a scan adding or dropping files changes it, and sends the
   next walk over every file. */
enum { FW_EP, FW_BOOK, FW_KINDS };
#define FW_IDS 1024
#define FW_POOL (32u << 10)
struct fwlist {
    int32_t ids[FW_IDS];
    uint16_t off[FW_IDS];           /* each path, in pool */
    char pool[FW_POOL];
    int n;                          /* entries held */
    unsigned used;                  /* pool bytes held */
    bool full;                      /* more than it holds */
};
static struct fwcache {
    struct fwlist l;
    bool ok;                        /* walked, the database unchanged */
    int total;                      /* the database's size then */
} fw_cache[FW_KINDS];

static bool is_book_file(const char *path);
static bool fw_is(int kind, const char *path)
{
    return kind == FW_EP ? is_episode(path) : is_book_file(path);
}

struct fwalk {
    struct tagcache_search *tcs;
    struct fwlist *l;               /* a full walk's finds; the cache's */
    int kind, i, total;
    bool cached, done;
};

/* l: where a walk over every file keeps its finds until it ends, the
   cache itself unless the walk spans frames (NULL) */
static bool fw_begin(struct fwalk *w, int kind, struct tagcache_search *tcs, struct fwlist *l)
{
    struct fwcache *fc = &fw_cache[kind];
    if (!rb->tagcache_search(tcs, tag_filename))
        return false;
    w->tcs = tcs;
    w->kind = kind;
    w->i = 0;
    w->total = rb->tagcache_get_stat()->total_entries;
    w->cached = fc->ok && w->total == fc->total;
    w->done = false;
    if (w->cached)
    {
        fw_cached++;
        w->l = &fc->l;
        return true;
    }
    fw_full++;
    w->l = l ? l : &fc->l;
    if (w->l == &fc->l)
        fc->ok = false;             /* rewritten as it goes */
    w->l->n = 0;
    w->l->used = 0;
    w->l->full = false;
    return true;
}

/* the next file of the kind: its path in tcs_buf, the search on its
   entry. A walk over every file reads past those of the other kinds, a
   whole music library between two episodes: with later, it stops there
   once budget_us have passed since t0, says so, and the next call takes
   up from that file. */
static bool fw_next_in(struct fwalk *w, unsigned long t0, unsigned long budget_us,
                       bool *later)
{
    struct tagcache_search *tcs = w->tcs;
    struct fwlist *l = w->l;
    if (w->cached)
    {
        if (w->i >= l->n)
            return false;
        rb->strlcpy(tcs_buf, l->pool + l->off[w->i], sizeof(tcs_buf));
        tcs->idx_id = l->ids[w->i++];
        return true;
    }
    while (rb->tagcache_get_next(tcs, tcs_buf, sizeof(tcs_buf)))
    {
        if (!fw_is(w->kind, tcs_buf))
        {
            if (later && NOW_US() - t0 >= budget_us)
            {
                *later = true;
                return false;
            }
            continue;
        }
        size_t len = rb->strlen(tcs_buf) + 1;
        if (l->n < FW_IDS && l->used + len <= FW_POOL)
        {
            l->ids[l->n] = tcs->idx_id;
            l->off[l->n] = l->used;
            rb->memcpy(l->pool + l->used, tcs_buf, len);
            l->used += len;
            l->n++;
        }
        else
            l->full = true;
        return true;
    }
    w->done = true;
    return false;
}

static bool fw_next(struct fwalk *w)
{
    return fw_next_in(w, 0, 0, NULL);
}

/* the search closed; a walk over every file that ran to its end, the
   database unchanged meanwhile, stands for the next ones */
static void fw_end(struct fwalk *w)
{
    struct fwcache *fc = &fw_cache[w->kind];
    struct fwlist *l = w->l;
    rb->tagcache_search_finish(w->tcs);
    if (w->cached || !w->done || l->full
        || rb->tagcache_get_stat()->total_entries != w->total)
        return;
    if (l != &fc->l)
    {
        rb->memcpy(fc->l.ids, l->ids, l->n * sizeof(int32_t));
        rb->memcpy(fc->l.off, l->off, l->n * sizeof(uint16_t));
        rb->memcpy(fc->l.pool, l->pool, l->used);
        fc->l.n = l->n;
        fc->l.used = l->used;
        fc->l.full = false;
    }
    fc->ok = true;
    fc->total = w->total;
}

/* shows' and episodes' covers are looked for in their own order: keys of
   their own, apart from the albums' */
static uint32_t pod_key(uint32_t k, uint32_t salt)
{
    k = (k ^ salt * 0x9e3779b1u) * 16777619u;
    return k ? k : 1;
}
static uint32_t ep_key(const char *path) { return pod_key(name_key(db_rel(path)), 2); }

/* an episode without an album tag: its folder's show, or, loose in
   /Podcasts, its artist's, else the one show of the rest */
#define LOOSE_SHOW "Other episodes"
static uint32_t ep_untagged(const char *path, const char *artist, char *buf, size_t n)
{
    char dir[MAX_PATH];
    rb->strlcpy(dir, db_rel(path), sizeof(dir));
    *rb->strrchr(dir, '/') = '\0';
    bool loose = !rb->strcasecmp(dir, "/podcasts");
    if (loose && artist && artist[0] && artist[0] != '<')
    {
        if (buf)
            rb->strlcpy(buf, artist, n);
        return pod_key(name_key(artist) ^ 0x40000000u, 1);
    }
    if (buf)
        rb->strlcpy(buf, loose ? LOOSE_SHOW : rb->strrchr(dir, '/') + 1, n);
    return pod_key(name_key(dir) ^ 0x80000000u, 1);
}

/* the show's name in buf; its key, which is its cover's too */
static uint32_t ep_show(struct tagcache_search *tcs, const char *path, char *buf, size_t n)
{
    if (entry_tag(tcs, tag_album, buf, n))
        return pod_key(name_key(buf), 1);
    char artist[MAX_PATH];
    if (!entry_tag(tcs, tag_artist, artist, sizeof(artist)))
        artist[0] = '\0';
    return ep_untagged(path, artist, buf, n);
}

static uint32_t book_of(const char *path, const char *album, char *buf, size_t n);
static const char *id3_book_tag(const struct mp3entry *id3);

/* a track's cover key and, for an episode, its show's, which stands in
   when the episode embeds none; a book's file, its book's, as the books'
   list has it: not its album's, which another edition may share */
static void track_cover(const struct mp3entry *id3, uint32_t *key, uint32_t *show)
{
    *show = 0;
    if (is_book_file(id3->path))
    {
        char title[8];
        *key = book_of(id3->path, id3_book_tag(id3), title, sizeof(title));
        return;
    }
    if (!is_episode(id3->path))
    {
        *key = track_key(id3);
        return;
    }
    *key = ep_key(id3->path);
    uint32_t k = name_key(id3->album);
    if (k)
    {
        *show = pod_key(k, 1);
        return;
    }
    *show = ep_untagged(id3->path, id3->artist, NULL, 0);
}

/* newest first: shows by their latest episode, episodes by date or, those
   under way, by when they were heard */
static int cmp_newest(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    return x->seek != y->seek ? (y->seek > x->seek ? 1 : -1) : rb->strcasecmp(x->name, y->name);
}

static int32_t clamp32(long v) { return v > INT32_MAX ? INT32_MAX : (int32_t)v; }

/* the shows, led by the episodes under way when there are any, under the
   cover of the one heard last */
static int shows_unread;
static bool load_shows(struct column *c)
{
    static short unread[POD_SHOWS], total[POD_SHOWS];
    /* In Progress's stack: the two episodes heard last, as its list
       opens on them */
    static char ip_path[2][MAX_PATH];
    uint32_t ip_key[2] = { 0, 0 };
    long ip_last[2] = { LONG_MIN, LONG_MIN };
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    char buf[48];
    struct fwalk w;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    if (!arena_items(a, 1) || !fw_begin(&w, FW_EP, &tcs, NULL))
        return false;
    int n = 1, prog = 0;            /* row 0: those under way */
    shows_unread = 0;
    while (fw_next(&w))
    {
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        prog += e.state == EP_PROG;
        uint32_t key = ep_show(&tcs, tcs_buf, sub_buf, sizeof(sub_buf));
        int k = 1;
        while (k < n && c->items[k].key != key)
            k++;
        if (k == n)
        {
            struct item *it = n <= POD_SHOWS ? arena_items(a, 1) : NULL;
            if (!it)
                continue;
            rb->memset(it, 0, sizeof(*it));
            it->name = arena_str(a, sub_buf);
            it->file = arena_str(a, tcs_buf);
            it->key = key;
            it->sort = k - 1;
            it->seek = INT32_MIN;
            unread[k - 1] = total[k - 1] = 0;
            if (!it->name || !it->file)
            {
                a->items_used -= sizeof(struct item);
                continue;
            }
            n++;
        }
        struct item *it = &c->items[k];
        it->seek = MAX(it->seek, clamp32(e.mtime));
        unread[it->sort] += e.state == EP_NEW;
        total[it->sort]++;
        shows_unread += e.state == EP_NEW;
        if (e.state == EP_PROG && e.last > ip_last[1])
        {
            int s = e.last > ip_last[0] ? 0 : 1;
            if (!s)
            {
                ip_last[1] = ip_last[0];
                ip_key[1] = ip_key[0];
                rb->strcpy(ip_path[1], ip_path[0]);
            }
            ip_last[s] = e.last;
            ip_key[s] = key;
            rb->strlcpy(ip_path[s], tcs_buf, MAX_PATH);
        }
    }
    fw_end(&w);
    for (int k = 1; k < n; k++)
    {
        struct item *it = &c->items[k];
        int u = unread[it->sort], t = total[it->sort];
        if (u)
            rb->snprintf(buf, sizeof(buf), "%d unplayed", u);
        else
            rb->snprintf(buf, sizeof(buf), "%d episode%s", t, t == 1 ? "" : "s");
        it->sub = arena_str(a, buf);
    }
    struct item *ip = &c->items[0];
    rb->memset(ip, 0, sizeof(*ip));
    if (prog)
    {
        ip->key = ip_key[0];
        ip->file = arena_str(a, ip_path[0]);
        if (prog > 1 && (ip->file2 = arena_str(a, ip_path[1])))
            ip->key2 = ip_key[1];
        ip->sort = -1;                  /* not a show */
    }
    rb->qsort(c->items + 1, n - 1, sizeof(struct item), cmp_newest);
    if (prog)
    {
        ip->name = "In Progress";
        rb->snprintf(buf, sizeof(buf), "%d episode%s", prog, prog == 1 ? "" : "s");
        ip->sub = arena_str(a, buf);
        c->count = n;
    }
    else
    {
        rb->memmove(c->items, c->items + 1, (n - 1) * sizeof(struct item));
        a->items_used -= sizeof(struct item);
        c->count = n - 1;
    }
    return c->count > 0;
}

/* a show's episodes, or (show 0) those under way across the shows */
static bool load_episodes(struct column *c)
{
    struct tagcache_search tcs;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    char buf[96];
    struct fwalk w;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    if (!fw_begin(&w, FW_EP, &tcs, NULL))
        return false;
    while (fw_next(&w))
    {
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        uint32_t key = ep_show(&tcs, tcs_buf, sub_buf, sizeof(sub_buf));
        if (c->show ? key != c->show : e.state != EP_PROG)
            continue;
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        it->file = arena_str(a, tcs_buf);
        it->name = entry_tag(&tcs, tag_title, fn_buf, sizeof(fn_buf))
                   ? arena_str(a, fn_buf) : it->file ? rb->strrchr(it->file, '/') + 1 : NULL;
        it->key = key;
        it->sort = e.state;
        it->idx = tcs.idx_id;
        it->len = clamp32(e.len);
        it->at = clamp32(e.at);
        it->seek = clamp32(c->show ? e.mtime : e.last);
        /* under way: how long is left; across the shows, whose it is */
        int m = 0;
        if (!c->show)
            m = rb->snprintf(buf, sizeof(buf), "%s \xc2\xb7 ", sub_buf);
        m = MIN(m, (int)sizeof(buf) - 1);
        if (e.state == EP_PROG)
            rb->snprintf(buf + m, sizeof(buf) - m, "%ld min left",
                         (MAX(0, e.len - e.at) + 59999) / 60000);
        else if (e.state == EP_DONE)
            rb->snprintf(buf + m, sizeof(buf) - m, "Played");
        else
            rb->snprintf(buf + m, sizeof(buf) - m, "%ld min", (e.len + 59999) / 60000);
        it->sub = arena_str(a, buf);
        if (!it->name || !it->file || !it->sub)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        c->count++;
    }
    fw_end(&w);
    rb->qsort(c->items, c->count, sizeof(struct item), cmp_newest);
    return c->count > 0;
}

/* ---------- audiobooks ---------- */
/* the database's files under /audiobooks. A book is their album, else
   their folder; an .m4b is a book of its own whatever its album, so is a
   file without one right in /audiobooks. Its chapters are its files in
   track order or, for a book of one file, the chapters the file holds,
   embedded or in a .cue beside it, as playback reads them. Chapters and
   books are under way, waiting or played as episodes are. */
#define BOOKS_MAX 64
#define SKIP_THRESH 3000    /* ms into a chapter, a skip back restarts it */

/* the chapters of the book playing or last started, which Now Playing
   names and skips between */
static struct column bcol;
static char bk_mem[32 * 1024] __attribute__((aligned(16)));
static struct arena barena = { bk_mem, sizeof(bk_mem), 0, 0 };

static bool is_book_file(const char *path)
{
    return !rb->strncasecmp(db_rel(path), "/audiobooks/", 12);
}

/* a file straight in /Podcasts or /Audiobooks, in no folder of its own */
static bool loose_file(const char *path)
{
    path = db_rel(path);
    const char *sl = rb->strrchr(path, '/');
    int n = sl - path;
    return (n == 9 && !rb->strncasecmp(path, "/podcasts", 9))
        || (n == 11 && !rb->strncasecmp(path, "/audiobooks", 11));
}

static bool is_m4b(const char *path)
{
    const char *dot = rb->strrchr(path, '.');
    return dot && !rb->strcasecmp(dot, ".m4b");
}

/* a file's book: its key, which is its cover's too, and its title in buf;
   album is the tag that names it (entry_book, id3_book_tag) */
static uint32_t book_of(const char *path, const char *album, char *buf, size_t n)
{
    char dir[MAX_PATH];
    path = db_rel(path);
    rb->strlcpy(dir, path, sizeof(dir));
    char *sl = rb->strrchr(dir, '/');
    *sl = '\0';
    bool tagged = album && album[0];
    bool own = is_m4b(path) || (!tagged && !rb->strcasecmp(dir, "/audiobooks"));
    if (tagged)
        rb->strlcpy(buf, album, n);
    else if (own)
    {
        rb->strlcpy(buf, sl + 1, n);
        char *dot = rb->strrchr(buf, '.');
        if (dot && dot != buf)
            *dot = '\0';
    }
    else
        rb->strlcpy(buf, rb->strrchr(dir, '/') + 1, n);
    if (own)
        return pod_key(name_key(path), 4);
    if (tagged)
        return pod_key(name_key(album), 3);
    return pod_key(name_key(dir) ^ 0x80000000u, 3);
}

/* a book file loose in /Audiobooks without an album tag is named by its
   title, which the chapters of one book share: they come together, and
   chapters titled each their own stay books of one file */
static bool book_by_title(const char *path)
{
    return loose_file(path) && !is_m4b(path);
}

static const char *id3_book_tag(const struct mp3entry *id3)
{
    if (id3->album && id3->album[0])
        return id3->album;
    return book_by_title(id3->path) ? id3->title : NULL;
}

/* book_of for the entry under tcs; the tag is read into sub_buf */
static uint32_t entry_book(struct tagcache_search *tcs, const char *path,
                           char *buf, size_t n)
{
    bool named = entry_tag(tcs, tag_album, sub_buf, sizeof(sub_buf))
        || (book_by_title(path)
            && entry_tag(tcs, tag_title, sub_buf, sizeof(sub_buf)));
    return book_of(path, named ? sub_buf : NULL, buf, n);
}

/* "3 h 22 min", "3 h", "45 min": minutes rounded up */
static void dur_str(char *buf, size_t n, long ms)
{
    long m = (MAX(0, ms) + 59999) / 60000;
    if (m < 60)
        rb->snprintf(buf, n, "%ld min", m);
    else if (m % 60)
        rb->snprintf(buf, n, "%ld h %ld min", m / 60, m % 60);
    else
        rb->snprintf(buf, n, "%ld h", m / 60);
}

/* under way first, the one heard last on top, then by title */
static int cmp_books(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    int px = x->sort == EP_PROG, py = y->sort == EP_PROG;
    if (px != py)
        return py - px;
    if (px && x->seek != y->seek)
        return y->seek > x->seek ? 1 : -1;
    return rb->strcasecmp(x->name, y->name);
}

/* the books, each with how long is left of how long it is; under way
   when some of it was heard and some not to its end */
static bool load_books(struct column *c)
{
    static unsigned char heard[BOOKS_MAX];  /* bit 0: a file heard, 1: one not played */
    struct tagcache_search tcs;
    struct fwalk w;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    if (!fw_begin(&w, FW_BOOK, &tcs, NULL))
        return false;
    while (fw_next(&w))
    {
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        uint32_t key = entry_book(&tcs, tcs_buf, fn_buf, sizeof(fn_buf));
        int k = 0;
        while (k < c->count && c->items[k].key != key)
            k++;
        if (k == c->count)
        {
            struct item *it = k < BOOKS_MAX ? arena_items(a, 1) : NULL;
            if (!it)
                continue;
            rb->memset(it, 0, sizeof(*it));
            it->name = arena_str(a, fn_buf);
            it->file = arena_str(a, tcs_buf);
            if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
                it->sub = arena_str(a, sub_buf);
            it->key = key;
            it->seek = INT32_MIN;
            heard[k] = 0;
            if (!it->name || !it->file)
            {
                a->items_used -= sizeof(struct item);
                continue;
            }
            c->count++;
        }
        struct item *it = &c->items[k];
        long left = e.state == EP_DONE ? 0 : e.state == EP_PROG ? MAX(0, e.len - e.at) : e.len;
        it->len = clamp32((long)it->len + left);
        it->at = clamp32((long)it->at + e.len);
        heard[k] |= (e.state != EP_NEW) | (e.state != EP_DONE) << 1;
        if (e.state != EP_NEW)
            it->seek = MAX(it->seek, clamp32(e.last));
    }
    fw_end(&w);
    for (int k = 0; k < c->count; k++)
        c->items[k].sort = !(heard[k] & 1) ? EP_NEW : !(heard[k] & 2) ? EP_DONE : EP_PROG;
    rb->qsort(c->items, c->count, sizeof(struct item), cmp_books);
    return c->count > 0;
}

/* names with their numbers compared as numbers: "(3)" before "(10)" */
static int nat_cmp(const char *a, const char *b)
{
#define IS_DIGIT(ch) ((ch) >= '0' && (ch) <= '9')
#define LOWER(ch) ((ch) >= 'A' && (ch) <= 'Z' ? (ch) | 0x20 : (ch))
    while (*a && *b)
    {
        if (IS_DIGIT(*a) && IS_DIGIT(*b))
        {
            while (*a == '0') a++;
            while (*b == '0') b++;
            int la = 0, lb = 0;
            while (IS_DIGIT(a[la])) la++;
            while (IS_DIGIT(b[lb])) lb++;
            if (la != lb)
                return la - lb;
            int r = rb->strncmp(a, b, la);
            if (r)
                return r;
            a += la;
            b += lb;
            continue;
        }
        int ca = LOWER((unsigned char)*a), cb = LOWER((unsigned char)*b);
        if (ca != cb)
            return ca - cb;
        a++;
        b++;
    }
    return (unsigned char)*a - (unsigned char)*b;
#undef IS_DIGIT
#undef LOWER
}

/* by disc and track, held in seek until sorted, then by file name */
static int cmp_chapters(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    if (x->seek != y->seek)
        return x->seek < y->seek ? -1 : 1;
    return nat_cmp(rb->strrchr(x->file, '/') + 1, rb->strrchr(y->file, '/') + 1);
}

/* a book of one file: the chapters it holds in its row's place, the
   file's state cut at them. Without two chapters, the row stays. The
   file's chapters are read once: read again at each walk's end, they
   held the disk up to 0.7 s behind the audio buffering on device. */
static void file_chapters(struct column *c)
{
    static struct mp3entry id3;
    static struct cuesheet cue;
    static char cue_of[MAX_PATH];   /* the file cue and id3 are of */
    static bool cue_ok;
    struct cuesheet_file cf;
    struct item one = c->items[0];
    if (rb->strcmp(cue_of, one.file))
    {
        int fd = rb->open(one.file, O_RDONLY);
        if (fd < 0)
            return;
        bool ok = rb->get_metadata(&id3, fd, one.file);
        rb->close(fd);
        cue_ok = ok && rb->look_for_cuesheet_file(&id3, &cf) && rb->parse_cuesheet(&cf, &cue);
        rb->strlcpy(cue_of, one.file, sizeof(cue_of));
    }
    if (!cue_ok || cue.track_count < 2 || !arena_items(c->ar, cue.track_count - 1))
        return;
    long flen = one.len > 0 ? one.len : (long)id3.length;
    char buf[24];
    c->count = cue.track_count;
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        long start = cue.tracks[i].offset;
        long end = i + 1 < c->count ? (long)cue.tracks[i + 1].offset : flen;
        *it = one;
        it->seek = clamp32(start);
        it->len = clamp32(MAX(0, end - start));
        const char *t = cue_str(&cue, cue.tracks[i].title);
        if (!t[0])
        {
            rb->snprintf(buf, sizeof(buf), "Chapter %d", i + 1);
            t = buf;
        }
        it->name = arena_str(c->ar, t);
        if (!it->name)
            it->name = "?";
        it->sort = one.sort != EP_PROG ? one.sort
                 : one.at >= end ? EP_DONE : one.at >= start ? EP_PROG : EP_NEW;
        it->at = it->sort == EP_PROG ? clamp32(one.at - start) : 0;
    }
}

/* the chapters of book c->show, its title and author */
static bool load_chapters(struct column *c)
{
    struct tagcache_search tcs;
    struct fwalk w;
    struct arena *a = c->ar;
    struct mp3entry *cur = playing_id3();
    char buf[24];
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    c->title = c->author = NULL;
    if (!fw_begin(&w, FW_BOOK, &tcs, NULL))
        return false;
    while (fw_next(&w))
    {
        if (entry_book(&tcs, tcs_buf, fn_buf, sizeof(fn_buf)) != c->show)
            continue;
        if (!c->title)
        {
            c->title = arena_str(a, fn_buf);
            if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
                c->author = arena_str(a, sub_buf);
        }
        struct epinfo e;
        ep_read(&tcs, tcs_buf, cur, &e);
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        it->file = arena_str(a, tcs_buf);
        it->name = entry_tag(&tcs, tag_title, fn_buf, sizeof(fn_buf))
                   ? arena_str(a, fn_buf) : it->file ? rb->strrchr(it->file, '/') + 1 : NULL;
        long disc = rb->tagcache_get_numeric(&tcs, tag_discnumber);
        long trk = rb->tagcache_get_numeric(&tcs, tag_tracknumber);
        it->seek = (disc > 0 ? disc : 0) * 1000 + (trk > 0 ? trk : 0);
        it->key = c->show;
        it->sort = e.state;
        it->len = clamp32(e.len);
        it->at = clamp32(e.at);
        it->idx = e.state == EP_NEW ? INT32_MIN : clamp32(e.last);
        if (!it->name || !it->file)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        c->count++;
    }
    fw_end(&w);
    rb->qsort(c->items, c->count, sizeof(struct item), cmp_chapters);
    for (int i = 0; i < c->count; i++)
        c->items[i].seek = -1;      /* a whole file: no place in it */
    if (c->count == 1)
        file_chapters(c);
    /* files all titled alike, the book's name often: numbered instead */
    bool same = c->count > 1;
    for (int i = 1; same && i < c->count; i++)
        same = !rb->strcmp(c->items[i].name, c->items[0].name);
    for (int i = 0; same && i < c->count; i++)
    {
        rb->snprintf(buf, sizeof(buf), "Chapter %d", i + 1);
        const char *s = arena_str(a, buf);
        if (s)
            c->items[i].name = s;
    }
    return c->count > 0;
}

/* bcol takes book key's chapters */
static void bcol_load(uint32_t key)
{
    rb->memset(&bcol, 0, sizeof(bcol));
    bcol.kind = K_CHAPTERS;
    bcol.ar = &barena;
    bcol.show = key;
    if (!load_chapters(&bcol))
        bcol.count = 0;
}

/* bcol takes a column of chapters, its strings copied */
static void bcol_copy(const struct column *s)
{
    struct arena *a = &barena;
    a->items_used = a->str_used = 0;
    bcol = *s;
    bcol.ar = a;
    bcol.count = 0;
    bcol.items = arena_items(a, s->count);
    if (!bcol.items)
        return;
    bcol.title = s->title ? arena_str(a, s->title) : NULL;
    bcol.author = s->author ? arena_str(a, s->author) : NULL;
    for (int i = 0; i < s->count; i++)
    {
        struct item *it = &bcol.items[i];
        *it = s->items[i];
        it->name = arena_str(a, it->name);
        it->file = i && !rb->strcmp(s->items[i].file, s->items[i - 1].file)
                   ? bcol.items[i - 1].file : arena_str(a, it->file);
        if (!it->name || !it->file)
            break;
        bcol.count++;
    }
}

/* the chapter of c at el ms into the playing file, or -1 when that is
   none of c's */
static int chapter_at(const struct column *c, const struct mp3entry *cur, long el)
{
    if (!cur || !c->count)
        return -1;
    const char *path = db_rel(cur->path);
    if (c->items[0].seek >= 0)
    {
        if (rb->strcasecmp(db_rel(c->items[0].file), path))
            return -1;
        int k = 0;
        while (k + 1 < c->count && c->items[k + 1].seek <= el)
            k++;
        return k;
    }
    for (int k = 0; k < c->count; k++)
        if (!rb->strcasecmp(db_rel(c->items[k].file), path))
            return k;
    return -1;
}

/* c's chapters as playback stands: the playing one under way and, in a
   file of chapters, those before it played and those after waiting. Its
   index, or -1 when none plays */
static int book_live_at(struct column *c, const struct mp3entry *cur)
{
    long el = cur ? (long)cur->elapsed : 0;
    int k = chapter_at(c, cur, el);
    if (k < 0)
        return -1;
    if (c->items[0].seek < 0)
    {
        c->items[k].sort = EP_PROG;
        c->items[k].at = clamp32(el);
        return k;
    }
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        it->sort = i < k ? EP_DONE : i > k ? EP_NEW : EP_PROG;
        it->at = i == k ? clamp32(el - it->seek) : 0;
    }
    return k;
}

static long book_left(const struct column *c)
{
    long left = 0;
    for (int i = 0; i < c->count; i++)
    {
        const struct item *it = &c->items[i];
        left += it->sort == EP_DONE ? 0 : it->sort == EP_PROG ? MAX(0, it->len - it->at) : it->len;
    }
    return left;
}

/* how long a book or a chapter lasts, has left, or that it was heard */
static void left_str(char *buf, size_t n, int state, long ms, bool book)
{
    if (state == EP_DONE)
    {
        rb->strlcpy(buf, book ? "Finished" : "Played", n);
        return;
    }
    dur_str(buf, n, ms);
    if (state == EP_PROG)
        rb->strlcat(buf, " left", n);
}

/* the second line of a row; books and chapters say where they stand,
   which playback moves, so theirs is made as it is drawn */
static const char *row_sub(const struct column *c, const struct item *it, char *buf, size_t n)
{
    if (c->kind == K_CHAPTERS)
    {
        left_str(buf, n, it->sort, it->sort == EP_PROG ? it->len - it->at : it->len, false);
        return buf;
    }
    if (c->kind != K_BOOKS)
        return it->sub;
    int m = 0;
    if (it->sub && it->sub[0])
        m = MIN(rb->snprintf(buf, n, "%s \xc2\xb7 ", it->sub), (int)n - 1);
    left_str(buf + m, n - m, it->sort, it->len, true);
    return buf;
}

/* ---------- playlists ---------- */
/* the .m3u/.m3u8 files of the core's playlist catalog. A playlist's rows
   are its lines as the core counts them, so that row n plays track n of
   the file the core loads; the database names those it has. */
#define PL_TRACKS 8192      /* the most listed; the file plays whole */
#define PL_NEW      (-1)    /* the playlists' first row's sort: New Playlist */
static char pl_file[MAX_PATH];      /* the playlist whose tracks are listed */

static const char *pl_dir(void)
{
    const char *d = rb->global_settings->playlist_catalog_dir;
    return d[0] ? d : "/Playlists";
}

/* their order, once one was moved: their files' names, one a line. Those
   not in it come after those in it, by name. */
#define PL_ORDER    ROCKBOX_DIR "/playlist_order.txt"
#define PL_UNLISTED 0x7fffffff

static bool is_playlist(const char *name)
{
    const char *ext = rb->strrchr(name, '.');
    return ext && (!rb->strcasecmp(ext, ".m3u") || !rb->strcasecmp(ext, ".m3u8"));
}

/* a playlist's lines as the core indexes them: '\n' and '\r' both end
   one, empty ones are none, the UTF-8 BOM is skipped. Long lines are cut. */
struct plreader { int fd, n, at; bool first; char buf[1024]; };

static void pl_open(struct plreader *r, int fd)
{
    r->fd = fd;
    r->n = r->at = 0;
    r->first = true;
}

static bool pl_line(struct plreader *r, char *line, int size)
{
    int len = 0;
    while (1)
    {
        if (r->at >= r->n)
        {
            r->n = rb->read(r->fd, r->buf, sizeof(r->buf));
            r->at = 0;
            if (r->n <= 0)
                break;
        }
        char ch = r->buf[r->at++];
        if (ch == '\n' || ch == '\r')
        {
            if (len)
                break;
            continue;
        }
        if (len < size - 1)
            line[len++] = ch;
    }
    line[len] = '\0';
    bool bom = r->first && !rb->strncmp(line, "\xef\xbb\xbf", 3);
    r->first = false;
    if (bom)
    {
        rb->memmove(line, line + 3, len - 2);
        len -= 3;
        if (!len)
            return pl_line(r, line, size);     /* nothing but the BOM */
    }
    return len > 0;
}

/* a line as a path from the root, the way the core reads it: '\' made
   '/', trailing blanks and a drive dropped, relative to the playlist's
   folder; "." and ".." folded */
static void pl_resolve(const char *dir, char *line, char *out, int size)
{
    char tmp[MAX_PATH];
    int n = rb->strlen(line);
    while (n && (line[n - 1] == ' ' || line[n - 1] == '\t'))
        line[--n] = '\0';
    for (char *p = line; *p; p++)
        if (*p == '\\')
            *p = '/';
    const char *s = line;
    if (((s[0] | 0x20) >= 'a' && (s[0] | 0x20) <= 'z') && s[1] == ':')
        s += 2;
    if (s[0] == '/')
        rb->strlcpy(tmp, s, sizeof(tmp));
    else
        rb->snprintf(tmp, sizeof(tmp), "%s/%s", dir, s);
    int o = 0;
    for (const char *p = tmp; *p; )
    {
        while (*p == '/')
            p++;
        const char *e = p;
        while (*e && *e != '/')
            e++;
        int l = e - p;
        if (l == 2 && p[0] == '.' && p[1] == '.')
            while (o > 0 && out[--o] != '/')
                ;
        else if (l && !(l == 1 && p[0] == '.') && o + 1 + l < size)
        {
            out[o++] = '/';
            rb->memcpy(out + o, p, l);
            o += l;
        }
        p = e;
    }
    if (!o)
        out[o++] = '/';
    out[o] = '\0';
}

/* a track's cover without its album's name: its folder's, as Now
   Playing keys an untagged one */
static uint32_t dir_key(const char *path)
{
    char dir[MAX_PATH];
    rb->strlcpy(dir, path, sizeof(dir));
    char *sl = rb->strrchr(dir, '/');
    if (sl)
        *sl = '\0';
    return name_key(dir) ^ 0x80000000u;
}

/* a path's hash, case folded as FAT names are */
static uint32_t path_hash(const char *s)
{
    uint32_t h = 2166136261u;
    while (*s)
    {
        unsigned char ch = *s++;
        h = (h ^ (ch >= 'A' && ch <= 'Z' ? ch | 0x20 : ch)) * 16777619u;
    }
    return h;
}

struct plhash { uint32_t h; int i; };
static struct plhash pl_hs[PL_TRACKS];
static int cmp_plhash(const void *a, const void *b)
{
    const struct plhash *x = a, *y = b;
    return x->h < y->h ? -1 : x->h > y->h;
}

/* the database's entry under tcs against the n sorted paths hashed in hs:
   each one it is goes to hit() and out of hs; how many */
static int db_match(struct tagcache_search *tcs, struct plhash *hs, int n,
                    const char *(*path)(int), void (*hit)(struct tagcache_search *, int))
{
    const char *p = db_rel(tcs_buf);
    uint32_t h = path_hash(p);
    int lo = 0, hi = n, got = 0;
    while (lo < hi)
    {
        int mid = (lo + hi) / 2;
        if (hs[mid].h < h)
            lo = mid + 1;
        else
            hi = mid;
    }
    for (int j = lo; j < n && hs[j].h == h; j++)
    {
        int i = hs[j].i;
        if (i < 0 || rb->strcasecmp(db_rel(path(i)), p))
            continue;
        hs[j].i = -1;
        got++;
        hit(tcs, i);
    }
    return got;
}

/* one pass over the database for the n paths hashed in pl_hs: each one
   found goes to hit() with its entry, a path listed twice twice */
static struct column *db_col;
static void db_pass(int n, const char *(*path)(int), void (*hit)(struct tagcache_search *, int))
{
    rb->qsort(pl_hs, n, sizeof(pl_hs[0]), cmp_plhash);
    struct tagcache_search tcs;
    int left = n;
    if (!left || !rb->tagcache_search(&tcs, tag_filename))
        return;
    while (left && rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
        left -= db_match(&tcs, pl_hs, n, path, hit);
    rb->tagcache_search_finish(&tcs);
}

/* ---------- rows checked ---------- */
#define PT_ADD      (-1)    /* an empty playlist's only row's sort: Add Tracks */
/* level 1's more: a playlist's tracks, some 160 bytes each; Add Tracks'
   picks while the library is browsed for them */
#define PLTRACKS_MEM (1u << 20)

/* Select, in the menu of a playlist's track: the rows are checked one by
   one, by their place in the list, and the menu acts on those */
static struct {
    bool on;
    int n, last;            /* how many; the row checked last, -1 none */
    int moving;             /* lifted as one row: how many it stands for */
    uint8_t bits[PL_TRACKS / 8];
} psel;

static bool psel_has(int k)
{
    return k < PL_TRACKS && (psel.bits[k >> 3] >> (k & 7) & 1);
}

static void psel_set(int k, bool on)
{
    if (k >= PL_TRACKS || psel_has(k) == on)
        return;
    psel.bits[k >> 3] ^= 1 << (k & 7);
    psel.n += on ? 1 : -1;
    if (on)
        psel.last = k;
}

static void psel_start(int k)
{
    rb->memset(&psel, 0, sizeof(psel));
    psel.on = true;
    psel_set(k, true);
}

/* Add Tracks: the library browsed for a playlist. Tracks are checked
   there, one by one or by the album, the artist, the genre, and go to the
   playlist together. Kept by path in the order checked, in the memory
   level 1 has for a playlist's tracks, and found by hash. A row that
   holds tracks is whole or in part by what the database says its tracks
   are, whichever way they were checked: read when the row shows, and
   again once the checked tracks changed (gen). */
struct asel { uint32_t h; const char *file; };
struct acnt { uint32_t id, gen; uint16_t n, tot; };     /* checked, of all its tracks */
#define AT_SLOTS    16384       /* twice the most kept, PL_TRACKS */
#define AT_CNTS     2048
static struct {
    bool on;
    char pl[MAX_PATH];      /* the playlist they are for */
    char name[64];
    int n;
    uint32_t gen;           /* one more each time the tracks checked change */
    bool stale;             /* a row shows a count not read yet: draw again */
    unsigned long scan_us;  /* when the last count was read: one a frame */
    int last, last_d, last_up;  /* the track checked last, and its list */
    struct asel *e;
    size_t str_used;        /* the paths, from the top down */
    int16_t slot[AT_SLOTS];
    struct acnt cnt[AT_CNTS];
} addt;

static int at_find(const char *file)
{
    uint32_t h = path_hash(db_rel(file));
    for (unsigned s = h & (AT_SLOTS - 1); addt.slot[s] >= 0; s = (s + 1) & (AT_SLOTS - 1))
    {
        const struct asel *e = &addt.e[addt.slot[s]];
        if (e->h == h && e->file && !rb->strcasecmp(db_rel(e->file), db_rel(file)))
            return addt.slot[s];
    }
    return -1;
}

static void at_slot(int i)
{
    unsigned s = addt.e[i].h & (AT_SLOTS - 1);
    while (addt.slot[s] >= 0)
        s = (s + 1) & (AT_SLOTS - 1);
    addt.slot[s] = i;
}

static void at_index(void)
{
    rb->memset(addt.slot, 0xff, sizeof(addt.slot));
    for (int i = 0; i < addt.n; i++)
        at_slot(i);
}

/* the count kept for a row, made when it has none; full, they all go */
static struct acnt *at_cnt(uint32_t id)
{
    for (int pass = 0; pass < 2; pass++)
    {
        unsigned s = id % AT_CNTS;
        for (int i = 0; i < AT_CNTS; i++, s = (s + 1) % AT_CNTS)
        {
            if (!addt.cnt[s].id)
                addt.cnt[s].id = id;
            if (addt.cnt[s].id == id)
                return &addt.cnt[s];
        }
        rb->memset(addt.cnt, 0, sizeof(addt.cnt));
    }
    return NULL;
}

/* what names row k among the rows that hold tracks; 0, it holds none */
static uint32_t at_cid(const struct column *c, int k)
{
    int t = c->kind == K_ARTISTS ? 1 : c->kind == K_ALBUMS ? 2 : c->kind == K_GENRES ? 3 : 0;
    if (!t)
        return 0;
    return (path_hash(c->items[k].name) ^ (uint32_t)c->items[k].seek * 2654435761u) * 4 + t;
}

/* false: no room for one more */
static bool at_add(const char *file)
{
    if (at_find(file) >= 0)
        return true;
    size_t len = rb->strlen(file) + 1;
    if (addt.n >= PL_TRACKS
        || (addt.n + 1) * sizeof(struct asel) + addt.str_used + len > PLTRACKS_MEM)
        return false;
    addt.str_used += len;
    char *s = (char *)addt.e + PLTRACKS_MEM - addt.str_used;
    rb->memcpy(s, file, len);
    addt.e[addt.n] = (struct asel){ path_hash(db_rel(file)), s };
    at_slot(addt.n++);
    addt.gen++;
    return true;
}

/* one out: its place stays, empty, until at_pack() closes them all up */
static void at_drop(int i)
{
    addt.e[i].file = NULL;
    addt.gen++;
}

static void at_pack(void)
{
    int n = 0;
    for (int i = 0; i < addt.n; i++)
        if (addt.e[i].file)
            addt.e[n++] = addt.e[i];
    addt.n = n;
    at_index();
}

static const char *at_file(int i) { return addt.e[i].file; }

/* the playlists' first two tracks, keyed by album as their rows will be */
static const char *pl_head_path(int i)
{
    const struct item *it = &db_col->items[i >> 1];
    return i & 1 ? it->file2 : it->file;
}

static void pl_head_hit(struct tagcache_search *tcs, int i)
{
    struct item *it = &db_col->items[i >> 1];
    if (entry_tag(tcs, tag_album, sub_buf, sizeof(sub_buf)))
        *(i & 1 ? &it->key2 : &it->key) = album_key(sub_buf,
            entry_tag(tcs, tag_albumartist, fn_buf, sizeof(fn_buf))
            || entry_tag(tcs, tag_artist, fn_buf, sizeof(fn_buf))
                ? fn_buf : NULL);
}

/* the playlist of row it is the file named file */
static bool pl_named(const struct item *it, const char *file)
{
    int n = rb->strlen(it->name);
    return !rb->strncasecmp(file, it->name, n) && file[n] == '.'
           && !rb->strcasecmp(file + n + 1, it->name + n + 1);
}

static int cmp_plorder(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    if (x->sort != y->sort)
        return x->sort < y->sort ? -1 : 1;
    return rb->strcasecmp(x->name, y->name);
}

/* the rows in the order kept, by name without one */
static void pl_order(struct column *c)
{
    static struct plreader r;
    for (int i = 0; i < c->count; i++)
        c->items[i].sort = PL_UNLISTED;
    int fd = rb->open(PL_ORDER, O_RDONLY);
    if (fd >= 0)
    {
        pl_open(&r, fd);
        for (int rank = 0; pl_line(&r, tcs_buf, sizeof(tcs_buf)); rank++)
            for (int i = 0; i < c->count; i++)
                if (c->items[i].sort == PL_UNLISTED && pl_named(&c->items[i], tcs_buf))
                {
                    c->items[i].sort = rank;
                    break;
                }
        rb->close(fd);
    }
    rb->qsort(c->items, c->count, sizeof(struct item), cmp_plorder);
    for (int i = 0; i < c->count; i++)
        c->items[i].sort = 0;
}

/* the order kept: list c's, its row k named file instead, or left out */
static void pl_order_write(const struct column *c, int k, const char *file)
{
    int fd = rb->open(PL_ORDER, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    for (int i = 0; i < c->count; i++)
    {
        const struct item *it = &c->items[i];
        if (it->sort == PL_NEW)
            continue;
        if (i != k)
            rb->fdprintf(fd, "%s.%s\n", it->name, it->name + rb->strlen(it->name) + 1);
        else if (file)
            rb->fdprintf(fd, "%s\n", file);
    }
    rb->close(fd);
}

/* a playlist made: last in the order, when there is one */
static void pl_order_add(const char *name, const char *ext)
{
    int fd = rb->open(PL_ORDER, O_WRONLY | O_APPEND);
    if (fd < 0)
        return;
    rb->fdprintf(fd, "%s.%s\n", name, ext);
    rb->close(fd);
}

static bool pl_rows(struct column *c);

/* New Playlist, then the catalog's playlists */
static bool load_playlists(struct column *c)
{
    bool ok = pl_rows(c);
    struct item *it = arena_items(c->ar, 1);
    if (it)
    {
        rb->memmove(c->items + 1, c->items, c->count * sizeof(struct item));
        rb->memset(c->items, 0, sizeof(struct item));
        c->items[0].name = "New Playlist";
        c->items[0].sort = PL_NEW;
        c->count++;
    }
    return ok || c->count;
}

/* the catalog's playlists, each with its count and the covers of its
   first two tracks. The name is stored "Name\0ext": the file is name +
   '.' + ext. */
static bool pl_rows(struct column *c)
{
    static struct plreader r;
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    const char *pd = pl_dir();
    DIR *dir = rb->opendir(pd);
    if (!dir)
        return false;
    struct dirent *de;
    while ((de = rb->readdir(dir)))
    {
        if (!is_playlist((char *)de->d_name))
            continue;
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        char *name = (char *)arena_str(a, (char *)de->d_name);
        if (!name)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        *rb->strrchr(name, '.') = '\0';
        it->name = name;
        c->count++;
    }
    rb->closedir(dir);
    pl_order(c);
    char buf[32];
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        const char *ext = it->name + rb->strlen(it->name) + 1;
        rb->snprintf(fn_buf, sizeof(fn_buf), "%s%s%s.%s", pd,
                     pd[rb->strlen(pd) - 1] == '/' ? "" : "/", it->name, ext);
        int n = 0;
        int fd = rb->open(fn_buf, O_RDONLY);
        if (fd >= 0)
        {
            rb->strlcpy(sub_buf, fn_buf, sizeof(sub_buf));
            *rb->strrchr(sub_buf, '/') = '\0';
            pl_open(&r, fd);
            while (pl_line(&r, tcs_buf, sizeof(tcs_buf)))
            {
                if (tcs_buf[0] == '#')
                    continue;
                if (n++ < 2)
                {
                    pl_resolve(sub_buf, tcs_buf, fn_buf, sizeof(fn_buf));
                    const char *f = arena_str(a, fn_buf);
                    *(n == 1 ? &it->file : &it->file2) = f;
                    *(n == 1 ? &it->key : &it->key2) = f ? dir_key(f) : 0;
                }
            }
            rb->close(fd);
        }
        rb->snprintf(buf, sizeof(buf), "%d track%s", n, n == 1 ? "" : "s");
        it->sub = arena_str(a, buf);
    }
    int nh = 0;
    for (int i = 0; i < c->count && nh + 2 <= PL_TRACKS; i++)
    {
        const struct item *it = &c->items[i];
        if (it->file)
            pl_hs[nh++] = (struct plhash){ path_hash(db_rel(it->file)), 2 * i };
        if (it->file2)
            pl_hs[nh++] = (struct plhash){ path_hash(db_rel(it->file2)), 2 * i + 1 };
    }
    db_col = c;
    db_pass(nh, pl_head_path, pl_head_hit);
    return c->count > 0;
}

/* a playlist's track named from its entry */
static const char *pltrack_path(int i) { return db_col->items[i].file; }

static void pltrack_hit(struct tagcache_search *tcs, int i)
{
    struct item *it = &db_col->items[i];
    struct arena *a = db_col->ar;
    if (entry_tag(tcs, tag_title, sub_buf, sizeof(sub_buf)))
        it->name = arena_str(a, sub_buf) ?: it->name;
    if (entry_tag(tcs, tag_artist, sub_buf, sizeof(sub_buf)))
        it->sub = arena_str(a, sub_buf);
    /* an episode stands on its show's cover, keyed as the shows' list
       keys it, when it embeds none of its own (Up next draws them so) */
    if (db_col->kind == K_QUEUE && is_episode(it->file))
        it->key = ep_show(tcs, it->file, sub_buf, sizeof(sub_buf));
    else if (entry_tag(tcs, tag_album, sub_buf, sizeof(sub_buf)))
        it->key = album_key(sub_buf,
            entry_tag(tcs, tag_albumartist, fn_buf, sizeof(fn_buf))
                ? fn_buf : it->sub);
}

/* the database off the disk, its pass takes seconds: the tracks show
   under their files' names at once, and the pass goes on a slice a frame
   (plf_step), naming them as it finds them. Its paths are its own, the
   queue's naming uses pl_hs meanwhile; a track is found by its place in
   the file (idx), the rows moving under it. */
static struct {
    struct column *c;
    struct tagcache_search tcs;
    int n, left;
    bool on, searching;
} plf;
static struct plhash plf_hs[PL_TRACKS];

static void plf_stop(void)
{
    if (plf.searching)
        rb->tagcache_search_finish(&plf.tcs);
    plf.on = plf.searching = false;
}

/* the row of the track at place i in the file */
static int plf_row(int i)
{
    const struct item *items = plf.c->items;
    int n = plf.c->count;
    for (int d = 0; d < n; d++)
    {
        if (i + d < n && items[i + d].idx == i)
            return i + d;
        if (d && i - d >= 0 && items[i - d].idx == i)
            return i - d;
    }
    return i;
}

static const char *plf_path(int i) { return plf.c->items[plf_row(i)].file; }

static void plf_hit(struct tagcache_search *tcs, int i)
{
    int k = plf_row(i);
    pltrack_hit(tcs, k);
    plf.c->items[k].fit_w = plf.c->items[k].sfit_w = 0;
}

/* the pass on for budget_us at most; true when rows were named */
static bool plf_step(unsigned long budget_us)
{
    if (!plf.on)
        return false;
    unsigned long t0 = NOW_US();
    if (!plf.searching && !(plf.searching = rb->tagcache_search(&plf.tcs, tag_filename)))
    {
        plf_stop();
        return false;
    }
    int left = plf.left;
    bool end = false;
    db_col = plf.c;
    while (plf.left && !end && NOW_US() - t0 < budget_us)
    {
        if (!(end = !rb->tagcache_get_next(&plf.tcs, tcs_buf, sizeof(tcs_buf))))
            plf.left -= db_match(&plf.tcs, plf_hs, plf.n, plf_path, plf_hit);
    }
    bool named = plf.left != left;
    if (!plf.left || end)
        plf_stop();
    return named;
}

/* the name a track shows before the database names it, and the one it
   keeps when the database does not know it: its file's, without the
   extension, a track number ("03 ", "1-01 ") or underscores */
static const char *pl_pretty(struct arena *a, const char *file)
{
    const char *b = rb->strrchr(file, '/');
    b = b ? b + 1 : file;
    char tmp[256];
    rb->strlcpy(tmp, b, sizeof(tmp));
    char *dot = rb->strrchr(tmp, '.');
    if (dot && dot != tmp)
        *dot = '\0';
    char *s = tmp;
    for (int g = 0; g < 2; g++)     /* at most "disc-track": two groups */
    {
        char *p = s;
        while (*p >= '0' && *p <= '9' && p - s < 3)
            p++;
        if (p == s || (*p != ' ' && *p != '-' && *p != '.' && *p != '_'))
            break;
        while (*p == ' ' || *p == '-' || *p == '.' || *p == '_')
            p++;
        s = p;
    }
    if (!*s)
        s = tmp;
    for (char *p = s; *p; p++)
        if (*p == '_')
            *p = ' ';
    const char *r = rb->strcmp(s, b) ? arena_str(a, s) : NULL;
    return r ? r : b;
}

/* the open playlist's tracks in its order; one pass over the database
   names them, the file's name standing in for the others */
static bool load_pltracks(struct column *c)
{
    static struct plreader r;
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    int fd = rb->open(pl_file, O_RDONLY);
    if (fd < 0)
        return false;
    char dir[MAX_PATH];
    rb->strlcpy(dir, pl_file, sizeof(dir));
    *rb->strrchr(dir, '/') = '\0';
    pl_open(&r, fd);
    while (c->count < PL_TRACKS && pl_line(&r, tcs_buf, sizeof(tcs_buf)))
    {
        if (tcs_buf[0] == '#')
            continue;
        pl_resolve(dir, tcs_buf, fn_buf, sizeof(fn_buf));
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        it->file = arena_str(a, fn_buf);
        if (!it->file)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        it->name = pl_pretty(a, it->file);
        it->key = dir_key(it->file);
        it->idx = c->count;     /* its place in the file, kept when moved */
        pl_hs[c->count] = (struct plhash){ path_hash(db_rel(it->file)), c->count };
        c->count++;
    }
    rb->close(fd);
    if (!c->count)
    {
        /* none yet: the way to some */
        struct item *it = arena_items(a, 1);
        if (!it)
            return false;
        rb->memset(it, 0, sizeof(*it));
        it->name = "Add Tracks";
        it->sort = PT_ADD;
        c->count = 1;
        return true;
    }
    if (rb->tagcache_is_in_ram())
    {
        db_col = c;
        db_pass(c->count, pltrack_path, pltrack_hit);
    }
    else if (c->count)
    {
        rb->memcpy(plf_hs, pl_hs, c->count * sizeof(pl_hs[0]));
        rb->qsort(plf_hs, c->count, sizeof(plf_hs[0]), cmp_plhash);
        plf.c = c;
        plf.n = plf.left = c->count;
        plf.on = true;
    }
    return c->count > 0;
}

/* ---------- Add Tracks: the selection listed ---------- */
/* Review Selection lists the tracks checked, in the order they were. The
   rows point at the picker's own paths, which stand while it is open, and
   are named a block at a time as they show, as the queue's rows are: one
   database pass a block, and the names made so far go when the memory
   runs short. */
#define RV_BLOCK    32
#define RV_ROW_STR  512     /* a row's name, title and artist, at most */
static void review_fill(struct column *c, int k)
{
    struct arena *a = c->ar;
    if (a->size - a->items_used - a->str_used < RV_BLOCK * RV_ROW_STR)
    {
        for (int i = 0; i < c->count; i++)
        {
            struct item *it = &c->items[i];
            it->name = it->sub = NULL;
            it->fit_w = it->sfit_w = 0;
        }
        a->str_used = 0;
    }
    int b0 = MAX(k - RV_BLOCK / 2, 0), b1 = MIN(b0 + RV_BLOCK, c->count), n = 0;
    for (int i = b0; i < b1; i++)
    {
        struct item *it = &c->items[i];
        if (it->name)
            continue;
        it->name = pl_pretty(a, it->file);
        pl_hs[n++] = (struct plhash){ path_hash(db_rel(it->file)), i };
    }
    db_col = c;
    db_pass(n, pltrack_path, pltrack_hit);
}

/* the rows for what is checked; false when nothing is */
static bool load_review(struct column *c)
{
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    for (int i = 0; i < addt.n; i++)
    {
        const char *file = at_file(i);
        struct item *it = file ? arena_items(a, 1) : NULL;
        if (!file)
            continue;
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        it->file = file;
        c->count++;
    }
    return c->count > 0;
}

/* ---------- Music › Recent ---------- */
/* The queue a new one replaces is kept, when it played music: the core
   renames its control file to .old as it makes the new one; the shell
   takes that file, with where the queue stood. Taking it back swaps the
   two, so neither is lost. */
#define PQ_FILE     ROCKBOX_DIR "/prev_queue"
#define PQ_INFO     ROCKBOX_DIR "/prev_queue.dat"
#define PQ_TMP      ROCKBOX_DIR "/prev_queue.tmp"
struct pqinfo {
    int32_t index, elapsed, offset, amount;
    uint32_t crc, key;          /* its track's name, as the core checks it;
                                   its cover */
    char path[MAX_PATH], title[64];
    char path2[MAX_PATH];       /* a track further on, its cover under the
                                   first as a playlist's; empty for none */
};
#define PQ_LOOK 32              /* tracks looked through for path2 */
#define PQ_V1 offsetof(struct pqinfo, path2)    /* written before path2 */
enum { RC_TRACK, RC_PREV };     /* Recent's rows: a track, the queue */
#define RECENT_TRACKS   100     /* the tracks heard last, the queue's row aside */

/* Recent's first row, the queue kept: not a track of the list */
static bool rc_prev(const struct column *c, int k)
{
    return c->recent && c->items[k].sort == RC_PREV;
}

/* the queue's second cover: the first track of another folder, else the
   first other track; true once found in another folder */
static bool pq_second(char *path2, const char *path, const char *t)
{
    if (!rb->strcmp(t, path))
        return false;
    const char *sa = rb->strrchr(path, '/'), *sb = rb->strrchr(t, '/');
    bool other = !sa || !sb || sa - path != sb - t
                 || rb->strncmp(path, t, sa - path);
    if (other || !path2[0])
        rb->strlcpy(path2, t, MAX_PATH);
    return other;
}

/* a queue kept without its second cover: from its control file's tracks */
static void pq_second_from_file(struct pqinfo *q)
{
    static struct plreader r;
    char line[MAX_PATH + 16];
    int fd = rb->open(PQ_FILE, O_RDONLY);
    if (fd < 0)
        return;
    pl_open(&r, fd);
    for (int n = 0; n < PQ_LOOK && pl_line(&r, line, sizeof(line)); )
    {
        /* A:index:position:path, Q: the same */
        char *p = line;
        if ((p[0] != 'A' && p[0] != 'Q') || p[1] != ':')
            continue;
        n++;
        for (int colons = 0; *p && colons < 3; p++)
            colons += *p == ':';
        if (*p && pq_second(q->path2, q->path, p))
            break;
    }
    rb->close(fd);
}

static void resume_find(void);
static void col_place(struct column *c, int s);
static void header_for(int d);
static bool load_column(struct column *c);
static void launch_settle(void);

/* Recent's lists are to be read again (recent_sync), by the loop: the
   queue may have been replaced on the loader's thread, which leaves the
   lists alone */
static bool recent_stale;

/* a queue replaced or taken back: Recent's lists read again, each on the
   row it was on */
static void recent_sync(void)
{
    for (int d = 0; d <= depth; d++)
    {
        struct column *c = &cols[d];
        if (!c->recent || !c->count)
            continue;
        int s = c->sel;
        int sort = c->items[s].sort;
        static char file[MAX_PATH];     /* the arena is rewritten */
        if (sort != RC_PREV)
            rb->strlcpy(file, c->items[s].file, sizeof(file));
        load_column(c);
        for (int i = 0; i < c->count; i++)
            if (c->items[i].sort == sort
                && (sort == RC_PREV || !rb->strcmp(c->items[i].file, file)))
            {
                s = i;
                break;
            }
        col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
        header_for(d);
    }
}

/* the queue in place and where it stands, when it plays music: playing,
   or stopped where a resume would start */
static bool pq_capture(struct pqinfo *q)
{
    struct mp3entry *id3 = playing_id3();
    const char *path;
    if (id3)
    {
        int index;
        rb->playlist_get_resume_info(&index);
        q->index = index;
        q->elapsed = id3->elapsed;
        q->offset = id3->offset;
        path = id3->path;
        const char *rel = db_rel(path);
        q->crc = rb->crc_32(rel, rb->strlen(rel), -1);
    }
    else
    {
        resume_find();
        if (!resume_ok)
            return false;
        struct system_status *gs = rb->global_status;
        id3 = &resume_id3;
        path = resume_path;
        q->index = gs->resume_index;
        q->crc = gs->resume_crc32;
        q->elapsed = gs->resume_elapsed;
        q->offset = gs->resume_offset;
    }
    if (is_episode(path) || is_book_file(path))
        return false;
    q->amount = rb->playlist_amount();
    q->key = track_key(id3);
    struct playlist_track_info ti;
    q->path2[0] = '\0';
    for (int i = 1; i < MIN(q->amount, PQ_LOOK + 1); i++)
    {
        if (rb->playlist_get_track_info(NULL, (q->index + i) % q->amount, &ti) != 0)
            break;
        if (pq_second(q->path2, path, ti.filename))
            break;
    }
    rb->strlcpy(q->path, path, sizeof(q->path));
    rb->strlcpy(q->title, id3->title ? id3->title : leaf_name(path),
                sizeof(q->title));
    return true;
}

static bool pq_write(const struct pqinfo *q)
{
    int fd = rb->open(PQ_INFO, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    bool ok = rb->write(fd, q, sizeof(*q)) == (ssize_t)sizeof(*q);
    rb->close(fd);
    return ok;
}

static bool pq_read(struct pqinfo *q)
{
    int fd = rb->open(PQ_INFO, O_RDONLY);
    if (fd < 0)
        return false;
    ssize_t n = rb->read(fd, q, sizeof(*q));
    bool ok = n == (ssize_t)sizeof(*q) || n == (ssize_t)PQ_V1;
    if (n == (ssize_t)PQ_V1)
        q->path2[0] = '\0';
    rb->close(fd);
    return ok && rb->file_exists(PQ_FILE);
}

/* a new queue, as playlist_create makes it; the one it replaces kept
   when it played music. That one is read while it still plays (stopped,
   where it stood comes off the disk with its track's tags), then
   stopped: left playing, it refills the buffer under the control file's
   writes and a launch waits 0.6-3 s behind it (measured on device), and
   a playlist's file borrows the audio buffer, which restarts and
   rebuffers it. */
static int queue_new(const char *dir, const char *file)
{
    struct pqinfo q;
    bool keep = pq_capture(&q);
    if (rb->audio_status() & AUDIO_STATUS_PLAY)
        rb->audio_stop();
    if (!snd_req
        && rb->mixer_channel_status(PCM_MIXER_CHAN_PLAYBACK) != CHANNEL_PLAYING)
        snd_arm('q');
    int r = rb->playlist_create(dir, file);
    if (r != -1 && keep && rb->file_exists(PLAYLIST_CONTROL_FILE ".old"))
    {
        rb->remove(PQ_FILE);
        if (rb->rename(PLAYLIST_CONTROL_FILE ".old", PQ_FILE) == 0)
            pq_write(&q);
        recent_stale = true;
    }
    return r;
}

static bool idx_tag(struct tagcache_search *tcs, int idx, int tag, char *buf, long n)
{
    return rb->tagcache_retrieve(tcs, idx, tag, buf, n) && buf[0] && buf[0] != '<';
}

/* an episode's saved spot, read fresh at launch: handed to the core
   before the buffering, which then starts at the resume byte instead of
   the file's first. The core's autoresume learns the spot only once the
   track is being buffered from byte 0. */
static void ep_spot(int idx, long *el, long *off)
{
    *el = *off = 0;
    struct tagcache_search tcs;
    if (idx < 0 || !rb->tagcache_search(&tcs, tag_filename))
        return;
    tcs.idx_id = idx;
    *el = MAX(0, rb->tagcache_get_numeric(&tcs, tag_lastelapsed));
    *off = MAX(0, rb->tagcache_get_numeric(&tcs, tag_lastoffset));
    rb->tagcache_search_finish(&tcs);
}

/* a track heard, unless it is listed already (the one playing is, ahead
   of the database's own record of it). Its second line is the artist
   and the album, its cover the album's, keyed as a playlist's track
   keys it; aartist may be sub_buf, which the line is built in after. */
static void recent_add(struct column *c, int first, const char *title, const char *artist,
                       const char *album, const char *aartist, const char *file)
{
    struct arena *a = c->ar;
    for (int i = first; i < c->count; i++)
        if (!rb->strcasecmp(db_rel(c->items[i].file), db_rel(file)))
            return;
    struct item *it = arena_items(a, 1);
    if (!it)
        return;
    rb->memset(it, 0, sizeof(*it));
    it->key = album_key(album, aartist);
    if (!it->key)
        it->key = dir_key(file);
    int n = 0;
    if (artist[0])
        n = MIN((int)rb->strlcpy(sub_buf, artist, TAG_MAXLEN), TAG_MAXLEN - 1);
    if (album[0])
    {
        if (n)
            n += rb->strlcpy(sub_buf + n, " \xc2\xb7 ", sizeof(sub_buf) - n);
        rb->strlcpy(sub_buf + n, album, sizeof(sub_buf) - n);
    }
    else
        sub_buf[n] = '\0';
    it->sub = arena_str(a, sub_buf);
    it->file = arena_str(a, file);
    /* no title tag: the file's name, as Now Playing shows it */
    it->name = title[0] ? arena_str(a, title)
               : it->file ? rb->strrchr(it->file, '/') + 1 : NULL;
    if (!it->name || !it->sub || !it->file)
    {
        a->items_used -= sizeof(struct item);
        return;
    }
    c->count++;
}

/* the queue replaced last, then the tracks heard last, podcasts and
   books aside: the ones the database saw played last, the one playing
   first, as the database takes its play only later */
static bool load_recent(struct column *c)
{
    struct arena *a = c->ar;
    a->items_used = a->str_used = 0;
    c->items = (struct item *)(void *)a->base;
    c->count = 0;
    c->two = true;
    struct pqinfo q;
    struct item *it;
    if (pq_read(&q) && (it = arena_items(a, 1)))
    {
        if (!q.path2[0])
            pq_second_from_file(&q);
        rb->memset(it, 0, sizeof(*it));
        it->name = "Previous Queue";
        rb->snprintf(sub_buf, sizeof(sub_buf), "%ld track%s \xc2\xb7 %s", (long)q.amount,
                     q.amount == 1 ? "" : "s", q.title);
        it->sub = arena_str(a, sub_buf);
        it->file = arena_str(a, q.path);
        it->key = q.key;
        if (q.path2[0] && (it->file2 = arena_str(a, q.path2)))
            it->key2 = dir_key(q.path2);
        it->seek = -1;
        it->sort = RC_PREV;
        c->count++;
    }
    int first = c->count;
    struct tagcache_search tcs;
    if (!rb->tagcache_search(&tcs, tag_filename))
        return c->count > 0;
    static struct { long lp; int idx; } top[RECENT_TRACKS];
    static char alb_buf[TAG_MAXLEN], art_buf[TAG_MAXLEN];
    int nt = 0;
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
    {
        long lp = rb->tagcache_get_numeric(&tcs, tag_lastplayed);
        if (lp <= 0 || (nt == RECENT_TRACKS && lp <= top[nt - 1].lp)
            || is_episode(tcs_buf) || is_book_file(tcs_buf))
            continue;
        int i = nt < RECENT_TRACKS ? nt++ : nt - 1;
        for (; i > 0 && top[i - 1].lp < lp; i--)
            top[i] = top[i - 1];
        top[i].lp = lp;
        top[i].idx = tcs.idx_id;
    }
    struct mp3entry *cur = playing_id3();
    if (cur && cur->path[0] && !is_episode(cur->path) && !is_book_file(cur->path))
    {
        const char *ar = cur->albumartist ? cur->albumartist : cur->artist;
        rb->strlcpy(sub_buf, ar ? ar : "", TAG_MAXLEN);
        recent_add(c, first, cur->title ? cur->title : "", cur->artist ? cur->artist : "",
                   cur->album ? cur->album : "", sub_buf, cur->path);
    }
    for (int i = 0; i < nt && c->count - first < RECENT_TRACKS; i++)
    {
        int x = top[i].idx;
        if (!idx_tag(&tcs, x, tag_filename, fn_buf, sizeof(fn_buf)))
            continue;
        if (!idx_tag(&tcs, x, tag_title, tcs_buf, sizeof(tcs_buf)))
            tcs_buf[0] = '\0';
        if (!idx_tag(&tcs, x, tag_album, alb_buf, sizeof(alb_buf)))
            alb_buf[0] = '\0';
        if (!idx_tag(&tcs, x, tag_artist, art_buf, sizeof(art_buf)))
            art_buf[0] = '\0';
        if (!idx_tag(&tcs, x, tag_albumartist, sub_buf, TAG_MAXLEN))
            rb->strlcpy(sub_buf, art_buf, TAG_MAXLEN);
        recent_add(c, first, tcs_buf, art_buf, alb_buf, sub_buf, fn_buf);
    }
    rb->tagcache_search_finish(&tcs);
    return c->count > 0;
}

/* the slowest load of each kind of list, the drive up as it began and
   down: a load that reads the drive holds its button press for the read,
   and for the drive's wake when it was down (0.85 s measured on device) */
static struct { int n; unsigned long up_us, down_us; } loadstats[K_LANGS + 1];
static const char *const load_names[K_LANGS + 1] = {
    [K_ROOT] = "recent", [K_ARTISTS] = "artists", [K_ALBUMS] = "albums",
    [K_GENRES] = "genres", [K_TRACKS] = "tracks", [K_SHOWS] = "shows",
    [K_EPISODES] = "episodes", [K_PLAYLISTS] = "playlists",
    [K_PLTRACKS] = "playlist tracks", [K_BOOKS] = "books", [K_CHAPTERS] = "chapters",
};

/* the art loader prefetches from the list on screen: not while it is
   half built, which it is while the database reads yield */

/* The RAM copy is out from the commit until it is reloaded: a search
   opened then reads the indexes on disk, against the indexer's own
   reads and writes, and one column load so held handle() 15.4 s on
   device. (A search opened on the copy before that pins it: the
   commit waits, the search stays in RAM.) Such a column waits empty
   instead, and db_watch redoes it the moment the copy is back. */
static bool db_cols_wait;
static int db_defers;       /* for the journal */

static bool db_blocked(void)
{
    struct tagcache_stat *st = rb->tagcache_get_stat();
    return st && !st->ramcache && (st->updating || st->commit_step > 0);
}

static bool load_column(struct column *c)
{
    launch_settle();    /* a launch under way reads a list's rows */
    if (plf.c == c)
        plf_stop();
    c->stale = false;
    if (db_blocked()
        && c->kind != K_SHOWS && c->kind != K_EPISODES && c->kind != K_BOOKS
        && c->kind != K_CHAPTERS && c->kind != K_PLAYLISTS)
    {
        c->count = 0;
        c->stale = true;
        db_cols_wait = true;
        db_defers++;
        return true;
    }
    unsigned long t0 = NOW_US();
    bool up = storage_disk_is_active();
    cols_busy = true;
    bool ok = c->kind == K_SHOWS ? load_shows(c)
            : c->kind == K_EPISODES ? load_episodes(c)
            : c->kind == K_BOOKS ? load_books(c)
            : c->kind == K_CHAPTERS ? load_chapters(c)
            : c->recent ? load_recent(c)
            : c->kind == K_PLAYLISTS ? load_playlists(c)
            : c->kind == K_PLTRACKS ? load_pltracks(c) : load_tags(c);
    cols_busy = false;
    int k = c->recent ? K_ROOT : c->kind;
    unsigned long us = NOW_US() - t0;
    unsigned long *max = up ? &loadstats[k].up_us : &loadstats[k].down_us;
    loadstats[k].n++;
    if (us > *max)
        *max = us;
    return ok;
}

/* ---------- settings ---------- */
static const char *prow_label(const struct prow *p)
{
    return p->text ? p->text : (const char *)rb->str(p->lang);
}

static bool set_is(const struct settings_list *s, uint32_t f) { return (s->flags & f) == f; }
/* int and sound settings slide; bools switch; the rest show their value */
static bool set_slides(const struct settings_list *s)
{
    return set_is(s, F_INT_SETTING) || set_is(s, F_T_SOUND);
}

static bool row_slides(const struct prow *p, const struct settings_list *s)
{
    return p->kind == P_SETTING && !p->steps && set_slides(s);
}

static bool panel_slider(const struct column *c, int k)
{
    return c->kind == K_PANEL && row_slides(&c->ps->rows[k], c->ps->set[k]);
}

/* ---------- rows ---------- */
static bool row_is_header(const struct column *c, int k)
{
    return (c->kind == K_PANEL && c->ps->rows[k].kind == P_HEADER)
           || (c->kind == K_MENU && c->items[k].sort == MA_SEP);
}

/* rows with a line under their label are two lines high: a menu's with
   a value, Battery's switch with what it is for */
static bool row_tall(const struct column *c, int k)
{
    if (c->kind == K_PANEL)
        return c->ps->rows[k].kind == P_SETTING && c->ps->rows[k].off == OFF_BIG_BATT;
    return c->kind == K_MENU && (c->items[k].sort == MA_PAUSE || c->items[k].sort == MA_RATING);
}

/* how much the selection box covers row k at the animated position */
static int row_cover(const struct column *c, int k)
{
    int d = k * 256 - c->pos;
    if (d < 0) d = -d;
    return row_is_header(c, k) ? 0 : clampi(256 - d, 0, 256);
}

/* how open row k's margins are, 0..256, eased: the closing row runs the
   opening's curve backwards */
static int row_open(const struct column *c, int k)
{
    if (k == c->open_row) return ease(tw_lin(&c->open_tw, now_us));
    if (k == c->close_row) return ease(tw_lin(&c->close_tw, now_us));
    return 0;
}

/* albums, shows, the episodes under way, books, playlists with their
   tracks and a genre's tracks lead their rows with their cover: two-line
   rows, whether they have a detail */
static bool thumbs_in(const struct column *c)
{
    return c->kind == K_ALBUMS || c->kind == K_SHOWS || (c->kind == K_EPISODES && !c->show)
           || c->kind == K_PLAYLISTS || c->kind == K_PLTRACKS || c->kind == K_BOOKS
           || c->kind == K_QUEUE || c->recent
           || (c->kind == K_TRACKS && c->nfilt && c->filt_tag[0] == tag_genre);
}
static bool tall_rows(const struct column *c) { return c->two || thumbs_in(c); }
static int row_base(const struct column *c) { return tall_rows(c) ? ROW2_H : ROW_H; }
static int row_sel(const struct column *c) { return tall_rows(c) ? ROW2_SEL_H : ROW_SEL_H; }

/* the selected height of row k */
static int row_sel_k(const struct column *c, int k)
{
    return row_tall(c, k) ? ROW2_SEL_H : row_sel(c);
}

/* Podcasts' In Progress row: the episodes under way, across the shows */
static bool ip_row(const struct column *c, int k)
{
    return c->kind == K_SHOWS && k == 0 && c->count && c->items[0].sort < 0;
}
/* In Progress's list: its first two rows' covers are its row's stack */
static bool ip_list(const struct column *c)
{
    return c->kind == K_EPISODES && !c->show;
}

/* Recent: the previous queue's row ends on a gap, a rule midway, that
   parts it from the albums; Podcasts: In Progress's, from the shows */
#define PQ_GAP 16
static int pq_gap(const struct column *c, int k)
{
    return k == 0 && c->count > 1 && (rc_prev(c, 0) || ip_row(c, 0)) ? PQ_GAP : 0;
}

static int row_h(const struct column *c, int k)
{
    if (row_is_header(c, k))
        return c->kind == K_MENU ? MENU_SEP_H : HEADER_H;
    int o = row_open(c, k);
    int base = row_tall(c, k) ? ROW2_H : row_base(c);
    int h = base + (row_sel_k(c, k) - base) * o / 256;
    if (k == c->sel && panel_slider(c, k))
        h += (ROW_EDIT_H - ROW_SEL_H) * edit_p / 256;
    return h + pq_gap(c, k);
}

static void select_row(struct column *c, int s)
{
    if (s == c->open_row)
        return;
    int prev_p = tw_lin(&c->open_tw, now_us);
    int from = s == c->close_row ? tw_lin(&c->close_tw, now_us) : 0;
    tw_run(&c->close_tw, prev_p, 0, now_us, T_OPEN);
    tw_run(&c->open_tw, from, 256, now_us, T_OPEN);
    c->close_row = c->open_row;
    c->open_row = s;
    c->sel = s;
}

/* ---------- album art ---------- */
/* A cover is decoded once, by a background thread, to a 140 px square and a
   32 px thumbnail; both go to a cache on disk, so later visits only read
   them back. The thread runs between frames: Rockbox's JPEG decoder and
   scaler yield after every row of blocks, so a decode only ever takes a
   slice of a frame. Keys are the album's name; "<Untagged>" has none. */
#define ART_S       140
#define THUMB_S     32
#define THUMB_GAP   8
#define STACK_BX    3       /* a playlist's second cover, under its first */
#define STACK_BY    2
#define STACK_DW    6       /* the stack is that much wider */
#define STACK_DH    5       /* and taller */
#define EP_W        18          /* an episode's state, at its row's end */
#define EP_DOT      Q6(4)       /* new: a filled dot of that radius */
#define EP_RING     Q6(4)       /* under way: a ring of that centre radius */
#define EP_STROKE   Q6(1.1)     /* its half stroke */
#define EP_TRACK    96          /* what is left of it, of 256 */

/* the lead of a list's labels: the thumbnail, wider by the stack's
   offsets where a row has one */
static int lead_w(const struct column *c)
{
    int th = thumbs_in(c) ? THUMB_S + THUMB_GAP : 0;
    if (c->kind == K_PLAYLISTS || c->recent || ip_row(c, 0))
        th += STACK_DW;
    return th;
}

#define ART_PX      (ART_S * ART_S)
#define THUMB_PX    (THUMB_S * THUMB_S)
#define ART_DIR     ROCKBOX_DIR "/covers"
#define ART_IDX     ART_DIR "/art.idx"
#define ART_BIG     ART_DIR "/art140.dat"
#define ART_THUMB   ART_DIR "/art32.dat"
#define ART_MAGIC   0x4d415254ul        /* "MART" */
#define ART_VERSION 2
#define IDX_MAX     4096
#define THUMB_SLOTS 96
/* an artist's albums have their covers read ahead into RAM, nearest the
   selection first: the cover is there as the wheel passes over them */
#define ALBUM_AHEAD 24
/* two on screen, the playing track's, one spare; an artist's albums */
#define BIG_SLOTS   (4 + ALBUM_AHEAD)
#define WANT_THUMBS 12
#define PREFETCH    40      /* rows each side of the selection; < THUMB_SLOTS / 2 */
/* a decode's memory: its output and the decoder's own. A progressive JPEG
   is read at 1/4 scale where its coefficients fit beside the output, else
   at 1/8; this much keeps 1/4 for home's cover up to the core's limit
   (1600 px), where 1/8 would be scaled up to the panel. */
#define ART_SCRATCH (640 * 1024)
/* home's cover fills the panel's height. Decoding one at that size takes
   a second at rest and two to four as a track starts, when the disk and
   the CPU are the playback's (measured on device): longer than the way
   back to home. So the covers are kept at that size too, in a cache of
   their own; a track starting reads its cover back, and the loader fills
   the cache ahead, album by album, while nothing is pressed. */
#define HERO_S      LCD_HEIGHT
#define HERO_PX     (HERO_S * HERO_S)
#define ART_HBIG    ART_DIR "/art240.dat"
#define ART_HIDX    ART_DIR "/art240.idx"
#define HERO_SLOTS  2048    /* 115 KB each */
#define HX_IDLE     5000000ul   /* us without a press before the filling */
#define T_ART_FADE  150     /* ms, a cover that arrives fades in */
/* home's Music grid: its tiles, pooled; the pool holds every cell and the
   incoming faces of up to three flips */
#define HGP_S       56
#define HGP_PX      (HGP_S * HGP_S)
#define HGP_SLOTS   28
#define HG_BAG      64      /* random albums sampled for the grid to show */
#define HG_COLS     5       /* one spare column: it enters on the right */
#define HG_ROWS     5
#define HG_N        (HG_COLS * HG_ROWS)
enum { HGP_FREE, HGP_WANT, HGP_OK, HGP_NONE };

struct idxhdr { uint32_t magic, version, big, thumb; };
/* v: slot << 1 | has art; sig: the source the cover came from, its file
   and size. In RAM, v's top bit says the source was looked at again this
   session; a key with no cover is held there only, and in the file a
   later entry stands over an earlier one, a key's with no art drops it. */
struct idxent { uint32_t key, v, sig; };
#define IDX_CHECKED 0x80000000u
#define IDX_SLOT(v) ((int)(((v) & ~IDX_CHECKED) >> 1))
struct artslot { uint32_t key; unsigned long t, used; };
/* where a cover is looked for: as the album art setting says; a show's,
   its folder's image file first, then the first of its episodes that
   embeds one; an episode's, only what it embeds */
enum { AH_SETTING, AH_SHOW, AH_EPISODE };
/* the path is the want's own: the drawing code's strings live in column
   arenas that are recycled while the loader still holds the want, and a
   stale pointer once decoded another row's cover into this key's cache
   slot (covers swapped at random, kept across sessions) */
struct artwant { uint32_t key; int32_t seek; int how; char path[MAX_PATH]; };

static void want_set(struct artwant *w, uint32_t key, int32_t seek,
                     const char *path, int how)
{
    w->key = key;
    w->seek = seek;
    w->how = how;
    rb->strlcpy(w->path, path ? path : "", sizeof(w->path));
}

static struct idxent *aidx;             /* sorted by key */
static int aidx_n, art_slots;
static fb_data *thumb_px, *big_px, *art_tmp, *thumb_tmp;
static fb_data *scaled_px;      /* the last cover scaled at rest */
static uint32_t scaled_key;     /* whose */
static fb_data *hero_px;
static fb_data *hero_tmp;       /* a cover decoded for the cache alone */
static struct artslot hero;             /* key 0: nothing in hero_px */
/* the full-size cache's index: slot i of the data is key i, 0 for none.
   A cover whose source changed is dropped with art_forget, as its 140 px
   one is decoded anew. done: the albums the filling went through to the
   end. */
struct hxhdr { uint32_t magic, size, done; };
/* the full-size covers' own: those decoded before ART_SCRATCH held a
   progressive JPEG's coefficients at 1/4 were scaled up from 1/8, and the
   cache is filled anew */
#define HX_MAGIC    (ART_MAGIC + 1)
static uint32_t *hx;
static int hx_n;
static uint32_t hx_done;
static struct {
    int rd, dec, st, st_bad;
    unsigned long rd_max, dec_max, st_max;
} hst;
/* the playing track's cover, never let go of by the cache's covers in
   RAM: home shows it at once, whatever the lists read in meanwhile */
static uint32_t art_pin;
static struct artwant want_hero;
static bool hero_wanted;
static uint32_t hero_none;              /* the last key that had no cover */
static char *art_scratch;
static struct artslot thumbs[THUMB_SLOTS], bigs[BIG_SLOTS];
static unsigned long art_frame = 16;    /* frames drawn, for the LRU */
static unsigned long art_arrival;       /* when the last cover came in */
static struct artwant want_big[2], want_th[WANT_THUMBS];
static int n_want_big, n_want_th;
static bool art_idle, art_poked, art_quit;
static struct event_queue art_q;
static unsigned int art_tid;

/* a cover the screen waits for, read back from its cache: the read is
   made at the interface's priority. At the loader's own, the lowest, a
   thread that yields waiting for the drive is passed over sixteen times
   for each turn it takes while the interface has work (the scheduler's
   rule for a lower priority), and the cover comes that much later. */
static void art_urgent(bool on)
{
#ifdef HAVE_PRIORITY_SCHEDULING
    if (art_tid)
        rb->thread_set_priority(art_tid, on ? PRIORITY_USER_INTERFACE : PRIORITY_BACKGROUND);
#else
    (void)on;
#endif
}

static long art_stack[0x4000 / sizeof(long)];
static int art_fd_idx = -1, art_fd_big = -1, art_fd_th = -1;
static struct mp3entry art_id3;
static char art_path[MAX_PATH], art_img[MAX_PATH];
static struct {
    int dec, none, rd, again;
    int kept, same, redo;       /* "no cover" answers of earlier sessions */
    int probed;                 /* files read looking for an embedded picture */
    unsigned long none_max;     /* the longest lookup that found none */
    unsigned long dec_max, dec_sum, rd_max, rd_sum;
} ast;

static uint32_t name_key(const char *s)
{
    if (!s || !s[0] || !rb->strcmp(s, UNTAGGED))
        return 0;
    uint32_t h = 2166136261u;           /* FNV-1a */
    while (*s)
        h = (h ^ (unsigned char)*s++) * 16777619u;
    return h ? h : 1;
}

/* a music cover's cache key: the album and who made it, so two albums of
   the same name keep their own covers */
static uint32_t album_key(const char *album, const char *artist)
{
    uint32_t k = name_key(album);
    uint32_t a = k ? name_key(artist) : 0;
    if (a)
    {
        k ^= a * 2654435761u;
        if (!k)
            k = 1;
    }
    return k;
}

/* the playing track's cover: its album, or its folder when untagged */
static uint32_t track_key(const struct mp3entry *id3)
{
    uint32_t k = album_key(id3->album,
                           id3->albumartist ?: id3->artist);
    if (k || !id3->path[0])
        return k;
    char dir[MAX_PATH];
    rb->strlcpy(dir, id3->path, sizeof(dir));
    char *sl = rb->strrchr(dir, '/');
    if (sl)
        *sl = '\0';
    return name_key(dir) ^ 0x80000000u;
}

static int idx_find(uint32_t key)
{
    int lo = 0, hi = aidx_n - 1;
    while (lo <= hi)
    {
        int m = (lo + hi) / 2;
        if (aidx[m].key == key)
            return m;
        if (aidx[m].key < key) lo = m + 1; else hi = m - 1;
    }
    return -1;
}

/* key's entry set, added when it has none */
static void idx_set(uint32_t key, uint32_t v, uint32_t sig)
{
    int i = idx_find(key);
    if (i < 0)
    {
        if (aidx_n >= IDX_MAX)
            return;
        int lo = 0, hi = aidx_n;
        while (lo < hi)
        {
            int m = (lo + hi) / 2;
            if (aidx[m].key < key) lo = m + 1; else hi = m;
        }
        rb->memmove(&aidx[lo + 1], &aidx[lo], (aidx_n - lo) * sizeof(aidx[0]));
        aidx_n++;
        i = lo;
    }
    aidx[i] = (struct idxent){ key, v, sig };
}

static void idx_drop(uint32_t key)
{
    int i = idx_find(key);
    if (i < 0)
        return;
    aidx_n--;
    rb->memmove(&aidx[i], &aidx[i + 1], (aidx_n - i) * sizeof(aidx[0]));
}

static bool art_known_none(uint32_t key)
{
    int i = idx_find(key);
    return i >= 0 && !(aidx[i].v & 1);
}

static void art_close(void)
{
    if (art_fd_idx >= 0) rb->close(art_fd_idx);
    if (art_fd_big >= 0) rb->close(art_fd_big);
    if (art_fd_th >= 0) rb->close(art_fd_th);
    art_fd_idx = art_fd_big = art_fd_th = -1;
}

/* the index in RAM; a slot past the end of either data file was never
   completed and is dropped. Another layout starts the cache over. */
static void art_open(void)
{
    struct idxhdr h;
    rb->mkdir(ART_DIR);
    art_fd_idx = rb->open(ART_IDX, O_RDWR);
    art_fd_big = rb->open(ART_BIG, O_RDWR);
    art_fd_th = rb->open(ART_THUMB, O_RDWR);
    if (art_fd_idx < 0 || art_fd_big < 0 || art_fd_th < 0
        || rb->read(art_fd_idx, &h, sizeof(h)) != sizeof(h)
        || h.magic != ART_MAGIC || h.version != ART_VERSION
        || h.big != ART_S || h.thumb != THUMB_S)
    {
        art_close();
        rb->remove(ART_HIDX);   /* the full-size covers go with the cache */
        art_fd_idx = rb->open(ART_IDX, O_RDWR | O_CREAT | O_TRUNC, 0666);
        art_fd_big = rb->open(ART_BIG, O_RDWR | O_CREAT | O_TRUNC, 0666);
        art_fd_th = rb->open(ART_THUMB, O_RDWR | O_CREAT | O_TRUNC, 0666);
        h.magic = ART_MAGIC;
        h.version = ART_VERSION;
        h.big = ART_S;
        h.thumb = THUMB_S;
        if (art_fd_idx < 0 || art_fd_big < 0 || art_fd_th < 0
            || rb->write(art_fd_idx, &h, sizeof(h)) != sizeof(h))
            art_close();    /* no cache: covers are decoded on every visit */
        return;
    }
    int nb = rb->lseek(art_fd_big, 0, SEEK_END) / (int)(ART_PX * sizeof(fb_data));
    int nt = rb->lseek(art_fd_th, 0, SEEK_END) / (int)(THUMB_PX * sizeof(fb_data));
    int done = MIN(nb, nt), nread = 0;
    bool stale = false;
    /* who wrote a slot last owns its pixels; an unclean stop once let
       the index outlive short data files, slots were dealt again, and
       the old entries came back later pointing at other keys' covers
       (covers swapped at random between sessions). The loader is not
       up yet: its scratch holds slot -> last key. */
    uint32_t *owner = (uint32_t *)(void *)art_scratch;
    int nown = MIN(done, (int)(ART_SCRATCH / sizeof(*owner)));
    rb->memset(owner, 0, nown * sizeof(*owner));
    struct idxent e;
    while (rb->read(art_fd_idx, &e, sizeof(e)) == sizeof(e))
    {
        nread++;
        int slot = IDX_SLOT(e.v);
        if (!(e.v & 1))
        {
            /* no cover: with what that was read off (none_sig), it
               stands until the loader finds that changed; without, it
               was a cover's end and is looked for again */
            if (e.sig)
                idx_set(e.key, 0, e.sig);
            else
            {
                idx_drop(e.key);
                stale = true;
            }
        }
        else if (slot < nown)
        {
            art_slots = MAX(art_slots, slot + 1);
            idx_set(e.key, e.v & ~IDX_CHECKED, e.sig);
            owner[slot] = e.key;
        }
        else
            stale = true;
    }
    for (int i = 0; i < aidx_n; i++)
        ast.kept += !(aidx[i].v & 1);
    for (int i = aidx_n - 1; i >= 0; i--)
        if ((aidx[i].v & 1) && owner[IDX_SLOT(aidx[i].v)] != aidx[i].key)
        {
            aidx_n--;
            rb->memmove(&aidx[i], &aidx[i + 1], (aidx_n - i) * sizeof(aidx[0]));
            stale = true;
        }
    if (stale)
    {
        /* the file as RAM has it: what was dropped cannot come back */
        rb->lseek(art_fd_idx, sizeof(h), SEEK_SET);
        for (int i = 0; i < aidx_n; i++)
        {
            e = (struct idxent){ aidx[i].key, aidx[i].v & ~IDX_CHECKED, aidx[i].sig };
            rb->write(art_fd_idx, &e, sizeof(e));
        }
        rb->ftruncate(art_fd_idx, sizeof(h) + aidx_n * sizeof(e));
        rb->fsync(art_fd_idx);
    }
    else    /* appends go after the last whole entry */
        rb->lseek(art_fd_idx, sizeof(h) + nread * sizeof(e), SEEK_SET);
}

/* key's entry set, and written to the cache when save; synced so the
   entry is on disk only after the pixels it points at */
static void idx_put(uint32_t key, uint32_t v, uint32_t sig, bool save)
{
    idx_set(key, v, sig);
    if (save && art_fd_idx >= 0)
    {
        struct idxent e = { key, v & ~IDX_CHECKED, sig };
        rb->write(art_fd_idx, &e, sizeof(e));
        rb->fsync(art_fd_idx);
    }
}

/* a track of the album, into art_path */
static bool art_track(int32_t seek)
{
    struct tagcache_search tcs;
    if (!rb->tagcache_search(&tcs, tag_filename))
        return false;
    rb->tagcache_search_add_filter(&tcs, tag_album, seek);
    bool ok = rb->tagcache_get_next(&tcs, art_path, sizeof(art_path));
    rb->tagcache_search_finish(&tcs);
    return ok;
}

static bool art_embeds(void)
{
    int type = art_id3.albumart.type & AA_CLEAR_FLAGS_MASK;
    return art_id3.has_embedded_albumart && (type == AA_TYPE_JPG || type == AA_TYPE_PNG);
}

/* an image file beside art_path the core's search passes over, PNG being
   left out of it for the WPS, which does not decode it: into art_img */
static bool art_png_file(void)
{
    static const char *const names[] = { "cover.png", "folder.png" };
    const char *sl = rb->strrchr(art_path, '/');
    if (!sl)
        return false;
    for (int i = 0; i < (int)ARRAYLEN(names); i++)
    {
        rb->snprintf(art_img, sizeof(art_img), "%.*s/%s", (int)(sl - art_path),
                     art_path, names[i]);
        if (rb->file_exists(art_img))
            return true;
    }
    return false;
}

/* the file is a PNG, whatever its name says */
static bool art_is_png(const char *path)
{
    unsigned char head[8];
    int fd = rb->open(path, O_RDONLY);
    if (fd < 0)
        return false;
    bool png = rb->read(fd, head, sizeof(head)) == sizeof(head) && png_signature(head);
    rb->close(fd);
    return png;
}

/* the first file beside art_path that embeds a cover, into art_path and
   art_id3. Three files with a picture the decoder does not take (BMP or
   unknown) end the search: the rest of the show has the same, and reading
   a file's tags goes through the whole picture, over a megabyte each. */
#define EMB_SCAN 64
#define EMB_OTHER 3
static bool art_first_embedded(void)
{
    char *sl = rb->strrchr(art_path, '/');
    if (!sl)
        return false;
    *sl = '\0';
    DIR *dir = rb->opendir(art_path[0] ? art_path : "/");
    *sl = '/';
    if (!dir)
        return false;
    size_t dl = sl + 1 - art_path;
    bool ok = false;
    int other = 0;
    struct dirent *de;
    for (int n = 0; !ok && other < EMB_OTHER && n < EMB_SCAN && (de = rb->readdir(dir)); n++)
    {
        if (de->d_name[0] == '.' || (rb->dir_get_info(dir, de).attribute & ATTR_DIRECTORY))
            continue;
        rb->strlcpy(art_path + dl, (const char *)de->d_name, sizeof(art_path) - dl);
        bool read = rb->get_metadata(&art_id3, -1, art_path);
        ast.probed++;
        ok = read && art_embeds();
        other += read && !ok && art_id3.has_embedded_albumart;
    }
    rb->closedir(dir);
    return ok;
}

/* the source art_decode came to first, 0: none. A cover replaced has
   another size, nearly always: the file's for an image, the picture's for
   one embedded. An embedded picture's size is all of its signature: any
   track of the album gives the same one, where the track's path in it had
   a cover checked from another track (the one playing, not the list's)
   decoded again, and dropped at full size, once a session.
   art_sig_was: that older signature, still in the cache's index; equal,
   the source is the same and the entry is rewritten. */
static uint32_t art_sig, art_sig_was;
/* art_decode's false is an answer: it looked and there is no cover. Not
   so when it could not look (the file's tags unread) or when a picture
   it found would not decode. */
static bool art_none;

static uint32_t src_sig(const char *path, uint32_t a, uint32_t b)
{
    uint32_t h = name_key(path) ^ a * 2654435761u ^ b * 40503u;
    return h ? h : 1;
}

/* what "no cover" was read off, as a number: an episode's own file, or
   all that its show's folder holds, names and sizes. While that stays,
   the answer stands and is not looked for again: a show whose episodes
   carry a PNG picture had its 23 files read for one every session, 25 s
   of the loader in which no other cover came (on device). 0: not kept,
   as for an album, whose lookup is one file's. */
/* the decoders' version, in every "no cover" answer: one given before
   they took a format (PNG) is not taken as standing */
#define NONE_SALT 0x504e4701u
static uint32_t none_sig(const char *path, int how)
{
    if (how == AH_EPISODE)
    {
        int fd = rb->open(path, O_RDONLY);
        if (fd < 0)
            return 0;
        uint32_t size = (uint32_t)rb->ffilesize(fd);
        rb->close(fd);
        return src_sig(path, size, 1) ^ NONE_SALT;
    }
    if (how != AH_SHOW)
        return 0;
    static char dir[MAX_PATH];
    rb->strlcpy(dir, path, sizeof(dir));
    char *sl = rb->strrchr(dir, '/');
    if (!sl)
        return 0;
    *sl = '\0';
    DIR *d = rb->opendir(dir[0] ? dir : "/");
    if (!d)
        return 0;
    uint32_t h = 2166136261u;
    struct dirent *de;
    while ((de = rb->readdir(d)))
    {
        for (const char *s = (const char *)de->d_name; *s; s++)
            h = (h ^ (unsigned char)*s) * 16777619u;
        h = (h ^ (uint32_t)rb->dir_get_info(d, de).size) * 16777619u;
    }
    rb->closedir(d);
    h ^= NONE_SALT;
    return h ? h : 1;
}

/* the cover of art_path, scaled to fit an s px square and centred on the
   surface colour in dst; without dst, only where it is, in art_sig.
   AH_SETTING: embedded or in a file, in the order the album art setting
   prefers, files only when it is off (as PictureFlow does); AH_SHOW and
   AH_EPISODE: see their enum */
static bool art_decode(int s, fb_data *dst, int how)
{
    art_sig = art_sig_was = 0;
    art_none = false;
    if (!rb->get_metadata(&art_id3, -1, art_path))
        return false;
    int pref = how == AH_SHOW ? AA_PREFER_IMAGE_FILE
             : how == AH_EPISODE ? AA_PREFER_EMBEDDED : rb->global_settings->album_art;
    bool emb = art_embeds();
    const int fmt = FORMAT_NATIVE | FORMAT_RESIZE | FORMAT_KEEP_ASPECT;
    struct bitmap bm;
    int ret = -1;
    for (int pass = 0; pass < 3 && ret <= 0; pass++)
    {
        bm.width = bm.height = s;
        bm.data = (unsigned char *)art_scratch;
        /* a show without an image file: the first file of its folder
           that embeds one, whichever episode asks. The cache holds one
           cover a show, and the asking episode's own had it found
           changed, and decoded anew, each time another episode asked:
           an Ogg picture's size is its span in the file, page headers
           and all, bytes apart between files that carry the same one.
           Loose in /Podcasts or /Audiobooks, the files beside are other
           shows and books: the file's own. */
        if (pass == 2 && how == AH_SHOW && !loose_file(art_path))
        {
            static char asked[MAX_PATH];
            rb->strlcpy(asked, art_path, sizeof(asked));
            if (art_first_embedded())
                emb = true;
            else
            {
                /* none within reach: the asking file's, if it has one */
                rb->strlcpy(art_path, asked, sizeof(art_path));
                emb = emb && rb->get_metadata(&art_id3, -1, art_path) && art_embeds();
            }
        }
        if (pass != 1)
        {
            /* embedded: first when preferred, last when files are */
            if (!emb || pref != (pass == 0 ? AA_PREFER_EMBEDDED : AA_PREFER_IMAGE_FILE))
                continue;
            if (!art_sig)
            {
                art_sig = src_sig("", art_id3.albumart.size, 0);
                art_sig_was = src_sig(art_path, art_id3.albumart.pos,
                                      art_id3.albumart.size);
            }
            if (!dst)
                return true;
            int fd = rb->open(art_path, O_RDONLY);
            if (fd < 0)
                continue;
            rb->lseek(fd, art_id3.albumart.pos, SEEK_SET);
            if ((art_id3.albumart.type & AA_CLEAR_FLAGS_MASK) == AA_TYPE_PNG)
                ret = clip_png_fd(fd, art_id3.albumart.type, art_id3.albumart.size,
                                  &bm, ART_SCRATCH, C_SURFACE);
            else
                ret = rb->clip_jpeg_fd(fd, art_id3.albumart.type, art_id3.albumart.size,
                                       &bm, ART_SCRATCH, fmt, NULL);
            rb->close(fd);
        }
        else if (how != AH_EPISODE
                 && (rb->search_albumart_files(&art_id3, ":", art_img, sizeof(art_img))
                     || art_png_file()))
        {
            if (!art_sig)
            {
                int fd = rb->open(art_img, O_RDONLY);
                art_sig = src_sig(art_img, fd >= 0 ? (uint32_t)rb->ffilesize(fd) : 0, 0);
                if (fd >= 0)
                    rb->close(fd);
            }
            if (!dst)
                return true;
            const char *ext = rb->strrchr(art_img, '.');
            if (ext && !rb->strcasecmp(ext, ".bmp"))
                ret = rb->read_bmp_file(art_img, &bm, ART_SCRATCH, fmt, NULL);
            else if (art_is_png(art_img))
                ret = read_png_file(art_img, &bm, ART_SCRATCH, C_SURFACE);
            else
                ret = rb->read_jpeg_file(art_img, &bm, ART_SCRATCH, fmt, NULL);
        }
    }
    if (!dst || ret <= 0 || bm.width <= 0 || bm.height <= 0)
    {
        art_none = !art_sig;    /* every place looked in, no picture */
        return false;
    }
    int w = MIN(bm.width, s), h = MIN(bm.height, s);
    int ox = (s - w) / 2, oy = (s - h) / 2;
    const fb_data *src = (const fb_data *)(void *)art_scratch;
    for (int i = 0; i < s * s; i++)
        dst[i] = C_SURFACE;
    for (int y = 0; y < h; y++)
        rb->memcpy(dst + (oy + y) * s + ox, src + y * bm.width, w * sizeof(fb_data));
    return true;
}

/* box filter, an ss square down to a ds square */
static void box_scale(const fb_data *src, int ss, fb_data *dst, int ds)
{
    for (int ty = 0; ty < ds; ty++)
    {
        int y0 = ty * ss / ds, y1 = (ty + 1) * ss / ds;
        for (int tx = 0; tx < ds; tx++)
        {
            int x0 = tx * ss / ds, x1 = (tx + 1) * ss / ds;
            unsigned r = 0, g = 0, b = 0, n = (y1 - y0) * (x1 - x0);
            for (int y = y0; y < y1; y++)
                for (int x = x0; x < x1; x++)
                {
                    unsigned c = src[y * ss + x];
                    r += c >> 11;
                    g += (c >> 5) & 63;
                    b += c & 31;
                }
            dst[ty * ds + tx] = (fb_data)((r / n) << 11 | (g / n) << 5 | (b / n));
        }
    }
}

static int slot_of(const struct artslot *s, int n, uint32_t key)
{
    for (int i = 0; i < n; i++)
        if (s[i].key == key)
            return i;
    return -1;
}

/* the least recently drawn slot, never one drawn in the last frame nor one
   a pending want asks for */
static int slot_victim(struct artslot *s, int n, const struct artwant *keep, int nkeep)
{
    int best = -1;
    for (int i = 0; i < n; i++)
    {
        if (s[i].key && s[i].used + 1 >= art_frame)
            continue;
        if (s == bigs && s[i].key && s[i].key == art_pin)
            continue;
        bool kept = false;
        for (int j = 0; j < nkeep && !kept; j++)
            kept = s[i].key && keep[j].key == s[i].key;
        if (kept)
            continue;
        if (!s[i].key)
            return i;
        if (best < 0 || s[i].used < s[best].used)
            best = i;
    }
    return best;
}

/* how long the screen waited for a cover it asked for, for the journal:
   from the frame that first drew its empty square to its arrival, while
   every frame between went on asking. One in the cache is a read and
   should come at once; one to decode waits for a still screen first.
   The loader does one job at a time: the longest that ended with a
   cover still waited for is named. */
#define AW_N 8
static struct { uint32_t key; unsigned long t0, frame; bool cached; } aw[AW_N];
static unsigned long aw_max[2], aw_job_max;     /* to decode, in the cache */
static int aw_late;     /* cached ones that took half a second and more */
static long aw_max_up;  /* the uptime, in s, of the longest of those */
static const char *art_what = "";       /* the loader's job under way */
static const char *aw_job = "none";

static bool aw_live(int i)
{
    return aw[i].key && aw[i].frame + 1 >= art_frame;
}

static void aw_ask(uint32_t key)
{
    int spare = -1;
    for (int i = 0; i < AW_N; i++)
    {
        if (aw[i].key == key && aw_live(i))
        {
            aw[i].frame = art_frame;
            return;
        }
        if (!aw_live(i))
            spare = i;
    }
    if (spare < 0)
        return;
    aw[spare].key = key;
    aw[spare].t0 = NOW_US();
    aw[spare].frame = art_frame;
    aw[spare].cached = idx_find(key) >= 0;
}

static void aw_got(uint32_t key)
{
    for (int i = 0; i < AW_N; i++)
    {
        if (aw[i].key != key)
            continue;
        if (aw_live(i))
        {
            unsigned long dt = NOW_US() - aw[i].t0;
            if (aw[i].cached && dt > aw_max[1])
                aw_max_up = *rb->current_tick / HZ;
            aw_max[aw[i].cached] = MAX(aw_max[aw[i].cached], dt);
            aw_late += aw[i].cached && dt >= 500000ul;
        }
        aw[i].key = 0;
    }
}

static bool aw_waiting(void)
{
    for (int i = 0; i < AW_N; i++)
        if (aw_live(i))
            return true;
    return false;
}

static bool art_on_screen(uint32_t key)
{
    for (int j = 0; j < n_want_big; j++)
        if (want_big[j].key == key)
            return true;
    for (int j = 0; j < n_want_th; j++)
        if (want_th[j].key == key)
            return true;
    return hero_wanted && want_hero.key == key;
}

/* a fresh cover is not yet "drawn": the LRU may let it go before what
   the screen shows, and the wants keep the ones the screen asks for. Only
   one the screen waits for fades in: a prefetched one changes nothing. */
static void art_publish(struct artslot *s, uint32_t key)
{
    s->key = key;
    s->t = NOW_US();
    s->used = art_frame - 2;
    if (art_on_screen(key))
        art_arrival = s->t;
    if (s != &hero)
        aw_got(key);
}

/* art_tmp and thumb_tmp into the cache's slot, on the disk before the
   index entry that will point at them */
static bool art_store(int slot)
{
    int bb = ART_PX * sizeof(fb_data), tb = THUMB_PX * sizeof(fb_data);
    return rb->lseek(art_fd_big, (off_t)slot * bb, SEEK_SET) >= 0
           && rb->write(art_fd_big, art_tmp, bb) == bb
           && rb->lseek(art_fd_th, (off_t)slot * tb, SEEK_SET) >= 0
           && rb->write(art_fd_th, thumb_tmp, tb) == tb
           && rb->fsync(art_fd_big) >= 0
           && rb->fsync(art_fd_th) >= 0;
}

/* one cover into RAM: read back from the disk cache, or decoded (and then
   added to the cache). Nothing here yields between choosing a slot and
   filling it but the disk read, and the slot is marked empty during it.
   False when there was nothing to do: no slot could be freed. */
static bool art_load(uint32_t key, int32_t seek, const char *path, int how, bool big)
{
    int i = idx_find(key);
    if (i >= 0)
    {
        struct artslot *s = big ? bigs : thumbs;
        int n = big ? BIG_SLOTS : THUMB_SLOTS;
        int v = big ? slot_victim(s, n, want_big, n_want_big)
                    : slot_victim(s, n, want_th, n_want_th);
        if (v < 0)
            return false;
        int px = big ? ART_PX : THUMB_PX;
        fb_data *dst = (big ? big_px : thumb_px) + v * px;
        int fd = big ? art_fd_big : art_fd_th;
        s[v].key = 0;
        unsigned long t0 = NOW_US();
        int bytes = px * sizeof(fb_data);
        art_urgent(true);
        bool ok = fd >= 0 && rb->lseek(fd, (off_t)IDX_SLOT(aidx[i].v) * bytes, SEEK_SET) >= 0
                  && rb->read(fd, dst, bytes) == bytes;
        art_urgent(false);
        unsigned long dt = NOW_US() - t0;
        ast.rd++;
        ast.rd_sum += dt;
        ast.rd_max = MAX(ast.rd_max, dt);
        if (ok)
            art_publish(&s[v], key);
        else
            aidx[i].v = IDX_CHECKED;    /* unreadable: no cover for this session */
        return true;
    }

    if (path && path[0])
        rb->strlcpy(art_path, path, sizeof(art_path));
    unsigned long t0 = NOW_US();
    static bool dec_up;
    boost(&dec_up, true);       /* a cover comes in four times sooner */
    art_decoding = true;
    bool ok = ((path && path[0]) || art_track(seek)) && art_decode(ART_S, art_tmp, how);
    art_decoding = false;
    boost(&dec_up, false);
    unsigned long dt = NOW_US() - t0;
    if (!ok)
    {
        ast.none++;
        ast.none_max = MAX(ast.none_max, dt);
        /* none, kept with what that was read off when the lookup was an
           answer; else looked for again next session */
        uint32_t ns = art_none && path && path[0] ? none_sig(path, how) : 0;
        idx_put(key, IDX_CHECKED, ns, ns != 0);
        return true;
    }
    ast.dec++;
    ast.dec_sum += dt;
    ast.dec_max = MAX(ast.dec_max, dt);

    box_scale(art_tmp, ART_S, thumb_tmp, THUMB_S);
    int v = slot_victim(thumbs, THUMB_SLOTS, want_th, n_want_th);
    if (v >= 0)
    {
        rb->memcpy(thumb_px + v * THUMB_PX, thumb_tmp, THUMB_PX * sizeof(fb_data));
        art_publish(&thumbs[v], key);
    }
    bool wanted = big;
    for (int j = 0; j < n_want_big; j++)
        wanted |= want_big[j].key == key;
    v = wanted ? slot_victim(bigs, BIG_SLOTS, want_big, n_want_big) : -1;
    if (v >= 0)
    {
        rb->memcpy(big_px + v * ART_PX, art_tmp, ART_PX * sizeof(fb_data));
        art_publish(&bigs[v], key);
    }

    /* into the cache: the data first, the index entry that points at it
       last, so an interrupted write leaves no entry behind */
    if (art_fd_idx < 0 || aidx_n >= IDX_MAX || !art_store(art_slots))
        return true;
    idx_put(key, (uint32_t)art_slots++ << 1 | 1 | IDX_CHECKED, art_sig, true);
    return true;
}

/* the decoder gives the CPU back only once a row of blocks is done, tens
   of ms into a large JPEG: while the screen moves, covers are only read
   back from the cache, and decoding waits until it has been still a while */
#define T_ART_HOLD  200     /* ms */
static unsigned long ui_move_us;
static unsigned long ui_input_us;       /* the last press or wheel notch */
static bool art_deferred;

/* the full-size cache's index in RAM. Its files are opened for each read
   and write: the core's open files are few, and playback's come first. */
static void hx_open(void)
{
    struct hxhdr h;
    int bytes = HERO_PX * sizeof(fb_data);
    hx_n = 0;
    hx_done = 0;
    int fd = rb->open(ART_HIDX, O_RDONLY);
    if (fd >= 0)
    {
        if (rb->read(fd, &h, sizeof(h)) == sizeof(h)
            && h.magic == HX_MAGIC && h.size == HERO_S)
        {
            int n = rb->read(fd, hx, HERO_SLOTS * sizeof(hx[0]));
            hx_n = MAX(n, 0) / (int)sizeof(hx[0]);
            hx_done = h.done;
        }
        rb->close(fd);
    }
    /* an entry is written after its pixels: one past the data's end
       names nothing */
    fd = rb->open(ART_HBIG, O_RDONLY);
    if (fd >= 0)
    {
        hx_n = MIN(hx_n, (int)(rb->lseek(fd, 0, SEEK_END) / bytes));
        rb->close(fd);
    }
    else
        hx_n = 0;
    if (!hx_n)      /* the one-cover file this cache replaces */
        rb->remove(ART_DIR "/hero.dat");
}

static int hx_find(uint32_t key)
{
    for (int i = 0; i < hx_n; i++)
        if (hx[i] == key)
            return i;
    return -1;
}

static bool hx_read(int slot, fb_data *dst)
{
    int bytes = HERO_PX * sizeof(fb_data);
    unsigned long t0 = NOW_US();
    int fd = rb->open(ART_HBIG, O_RDONLY);
    bool ok = fd >= 0 && rb->lseek(fd, (off_t)slot * bytes, SEEK_SET) >= 0
              && rb->read(fd, dst, bytes) == bytes;
    if (fd >= 0)
        rb->close(fd);
    hst.rd++;
    hst.rd_max = MAX(hst.rd_max, NOW_US() - t0);
    return ok;
}

/* the index's header, with what the filling has been through */
static bool hx_head(int fi)
{
    struct hxhdr h = { HX_MAGIC, HERO_S, hx_done };
    return rb->lseek(fi, 0, SEEK_SET) >= 0 && rb->write(fi, &h, sizeof(h)) == sizeof(h);
}

/* slot's key, in RAM and in the open index */
static bool hx_name(int fi, int slot, uint32_t key)
{
    hx[slot] = key;
    return rb->lseek(fi, sizeof(struct hxhdr) + (off_t)slot * sizeof(key), SEEK_SET) >= 0
           && rb->write(fi, &key, sizeof(key)) == sizeof(key) && rb->fsync(fi) >= 0;
}

/* key's cover is another now: its slot is free */
static void hx_drop(uint32_t key)
{
    int slot = hx_find(key);
    if (slot < 0)
        return;
    int fi = rb->open(ART_HIDX, O_RDWR);
    if (fi >= 0)
    {
        hx_name(fi, slot, 0);
        rb->close(fi);
    }
    hx[slot] = 0;
}

/* px into the cache as key's: over its old slot or a free one, else after
   the last, else, the cache full, over any. The pixels are on the disk
   before the key that names them, and a slot changing hands is named by
   none meanwhile. */
static bool hx_store(uint32_t key, const fb_data *px)
{
    int bytes = HERO_PX * sizeof(fb_data);
    unsigned long t0 = NOW_US();
    int slot = hx_find(key);
    if (slot < 0)
        slot = hx_find(0);
    if (slot < 0)
        slot = hx_n < HERO_SLOTS ? hx_n : rb->rand() % HERO_SLOTS;
    /* empty: whatever the files held is another layout's */
    int fl = O_RDWR | O_CREAT | (hx_n ? 0 : O_TRUNC);
    int fi = rb->open(ART_HIDX, fl, 0666);
    int fd = rb->open(ART_HBIG, fl, 0666);
    bool ok = fi >= 0 && fd >= 0 && (hx_n || hx_head(fi))
              && (slot == hx_n || hx_name(fi, slot, 0))
              && rb->lseek(fd, (off_t)slot * bytes, SEEK_SET) >= 0
              && rb->write(fd, px, bytes) == bytes && rb->fsync(fd) >= 0
              && hx_name(fi, slot, key);
    if (fi >= 0)
        rb->close(fi);
    if (fd >= 0)
        rb->close(fd);
    if (ok)
    {
        hx_n = MAX(hx_n, slot + 1);
        hst.st++;
        hst.st_max = MAX(hst.st_max, NOW_US() - t0);
    }
    else
    {
        if (slot < hx_n)
            hx[slot] = 0;
        hst.st_bad++;
    }
    return ok;
}

/* home's cover at full size: read back from its cache, else, with decode,
   decoded and added to it. False when there was nothing to do: not in the
   cache and no decode, or the screen moves and decoding waits, unless
   moving says it must not */
static bool hero_load(const struct artwant *asked, bool decode, bool moving)
{
    /* its own copy, as art_check's: the cover is named, and written to
       the cache, by the key the load began with */
    static struct artwant own;
    own = *asked;
    const struct artwant *w = &own;
    int slot = hx_find(w->key);
    if (slot >= 0)
    {
        hero.key = 0;
        art_urgent(true);
        bool got = hx_read(slot, hero_px);
        art_urgent(false);
        if (got)
        {
            art_publish(&hero, w->key);
            return true;
        }
        hx[slot] = 0;           /* unreadable: decoded again, into a free slot */
    }
    if (!decode)
        return false;
    if (!moving && NOW_US() - ui_move_us < T_ART_HOLD * 1000ul)
    {
        art_deferred = true;
        return false;
    }
    hero.key = 0;
    if (w->path[0])
        rb->strlcpy(art_path, w->path, sizeof(art_path));
    static bool dec_up;
    unsigned long t0 = NOW_US();
    boost(&dec_up, true);
    art_decoding = true;
    bool ok = (w->path[0] || art_track(w->seek)) && art_decode(HERO_S, hero_px, w->how);
    art_decoding = false;
    boost(&dec_up, false);
    if (!ok)
    {
        hero_none = w->key;
        return true;
    }
    hst.dec++;
    hst.dec_max = MAX(hst.dec_max, NOW_US() - t0);
    /* on screen before it is written: the disk is the playback's just
       after a launch */
    art_publish(&hero, w->key);
    hx_store(w->key, hero_px);
    return true;
}

/* the playing track's full-size cover decoded as the track starts, not
   when home first shows it (blurry upscale meanwhile). One request a
   track, served after everything the screen asks: the draw-side version
   re-asked every frame and starved the lists (see the backlog). It does
   not wait for a still screen: the way back to home after a launch is
   all moves, and the cover has to be there on arrival. */
static struct artwant hero_pre;
static uint32_t hero_pre_show;  /* an episode's show: its cover, the episode having none */
static bool hero_pre_want;      /* set by the UI, cleared by the loader */

/* the Music grid's tile pool (loaded below, drawn by home) */
static fb_data *hgp_px;
static unsigned char hgp_state[HGP_SLOTS];
static uint32_t hgp_key[HGP_SLOTS];
static int32_t hgp_seek[HGP_SLOTS];
static int32_t hg_bag[2][HG_BAG];       /* one serves while one refills */
static int hg_bag_a;                    /* the serving bag */
static int hg_bag_n, hg_bag_used;
static bool hg_bag_want;
static int hg_walks, hg_albums;         /* sample walks; the library's albums */
static unsigned hgp_gen;        /* bumped on arrival: the screen redraws */
/* the grid's boot file: last session's tiles, raw, read before the
   database is even up; the grid starts full and the database's draws
   replace it tile by tile */
#define ART_GRID    ART_DIR "/grid.dat"
struct gridhdr { uint32_t magic, size, n; };
static int hg_boot_n;           /* tiles read into pool slots 0.. */
static int hg_boot_used;        /* how many the cells adopted */
static bool hg_boot_tried, hg_save_want;
static int hg_saved_n, hg_saves;        /* the last save's tiles; how often */
static int hg_swept;                    /* orphan slots reclaimed */
/* each cell's pool slot: -1 waits for one; an album without art is let
   go and the next of the bag is asked, so no tile stays a bare color */
static signed char hg_slot[HG_N];

/* the panels' boot file: the Podcasts and Audiobooks panels as last
   committed, read back at start so neither sits empty while the
   database comes up (behind the RAM copy, up to a minute) and the
   walks run. The walks correct it; a library changed over USB shows
   last session's panel only until then. The covers themselves come
   from the 140 px cache by the snapshot's keys, so they are up at
   once too. */
#define ART_PANELS  ART_DIR "/panels.dat"
struct panelsnap {
    uint32_t magic, size;
    struct podpanel p;
    struct bookpanel b;
};
static struct panelsnap pp_snap;    /* what the loader writes out */
static unsigned pp_gen;             /* UI bumps; the loader copies stable */
static bool pp_save_want;
static int pp_boot;                 /* 1: restored; journal */
static bool pod_known, bk_known;    /* restored or walked: empty is empty */
static int db_regens;   /* times a scan's changes had the lists redone */
static bool db_updating;    /* an update scan runs: empty panels say so */
static int db_checked;      /* its files so far */
/* General's Update Library was pressed, the scan count then: its end is
   told in a toast */
static bool lib_asked;
static int lib_scans;
static int db_gen_seen;     /* the database's changes the lists took in */
static int pp_saves;

/* a walk committed: the panels differ from the file? write them back
   (from the loader thread, behind everything the screen asks) */
static void pp_mark(void)
{
    if (pp_snap.magic
        && !rb->memcmp(&pp_snap.p, &pod, sizeof(pod))
        && !rb->memcmp(&pp_snap.b, &bk, sizeof(bk)))
        return;
    pp_snap.magic = ART_MAGIC;
    pp_snap.size = sizeof(pp_snap);
    pp_snap.p = pod;
    pp_snap.b = bk;
    pp_gen++;
    pp_save_want = true;
}

/* at start, once, on the UI thread: one short read */
static void panels_restore(void)
{
    int fd = rb->open(ART_PANELS, O_RDONLY);
    if (fd < 0)
        return;
    if (rb->read(fd, &pp_snap, sizeof(pp_snap)) == (ssize_t)sizeof(pp_snap)
        && pp_snap.magic == ART_MAGIC && pp_snap.size == sizeof(pp_snap))
    {
        pod = pp_snap.p;
        bk = pp_snap.b;
        pp_boot = 1;
        pod_known = bk_known = true;
    }
    else
        rb->memset(&pp_snap, 0, sizeof(pp_snap));
    rb->close(fd);
}

/* the loader's turn: write the snapshot whole, never a torn one */
static bool pp_job(void)
{
    if (!pp_save_want)
        return false;
    unsigned g = pp_gen;
    struct panelsnap *s = (struct panelsnap *)(void *)art_scratch;
    rb->memcpy(s, &pp_snap, sizeof(*s));
    if (g != pp_gen)
        return true;        /* changed under the copy: next pass */
    pp_save_want = false;
    int fd = rb->open(ART_PANELS, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0)
    {
        if (rb->write(fd, s, sizeof(*s)) != (ssize_t)sizeof(*s))
            rb->remove(ART_PANELS);
        else
            pp_saves++;
        rb->close(fd);
    }
    return true;
}

static bool art_missing(const struct artslot *s, int n, uint32_t key)
{
    return key && slot_of(s, n, key) < 0 && !art_known_none(key);
}

/* key's cover gone from RAM, wherever it was */
static void art_forget(uint32_t key)
{
    for (int i = 0; i < THUMB_SLOTS; i++)
        if (thumbs[i].key == key)
            thumbs[i].key = 0;
    for (int i = 0; i < BIG_SLOTS; i++)
        if (bigs[i].key == key)
            bigs[i].key = 0;
    if (hero.key == key)
        hero.key = 0;
    if (hero_none == key)
        hero_none = 0;
    hx_drop(key);
    if (scaled_key == key)
        scaled_key = 0;
    for (int i = 0; i < HGP_SLOTS; i++)
        if (hgp_state[i] == HGP_OK && hgp_key[i] == key)
            hgp_state[i] = HGP_WANT;    /* its tile reloads from the new source */
}

/* a cover read back from the cache, once a session: where it comes from
   looked up again, not decoded. Another file or another size: decoded
   anew into its slot; none any more: the key has none. While the screen
   moves, this waits. False when there was nothing to do. */
static bool art_check(const struct artwant *asked)
{
    int i = idx_find(asked->key);
    if (i < 0 || (aidx[i].v & IDX_CHECKED))
        return false;
    /* its own copy: the wants are the screen's, set anew by every frame
       drawn during the disk's waits. Read again after them, this one
       was another cover's: the Podcasts panel's cover decoded anew, the
       wheel moved on to Audiobooks, and the book's index entry was
       written pointing at the podcast's slot (on device, kept on disk). */
    static struct artwant own;
    own = *asked;
    const struct artwant *w = &own;
    if (!(aidx[i].v & 1))
    {
        /* no cover, an earlier session's answer: a folder's listing or
           a file's size tells whether it stands. Changed, the key is
           forgotten and looked for as one never seen. */
        uint32_t ns = w->path[0] ? none_sig(w->path, w->how) : 0;
        i = idx_find(w->key);
        if (i < 0)
            return true;
        if (ns && ns == aidx[i].sig)
        {
            aidx[i].v |= IDX_CHECKED;
            ast.same++;
        }
        else
        {
            idx_drop(w->key);
            ast.redo++;
            art_arrival = NOW_US();     /* the screen asks again */
        }
        return true;
    }
    /* nothing presses: the screen still, and the wheel calm as for any
       decode. A source found changed is decoded anew here, a second or
       two the loader cannot leave for what the screen asks next. */
    if (NOW_US() - ui_move_us < T_ART_HOLD * 1000ul || NOW_US() - ui_input_us < HX_IDLE)
    {
        art_deferred = true;
        return false;
    }
    aidx[i].v |= IDX_CHECKED;
    uint32_t v = aidx[i].v, was = aidx[i].sig;
    if (w->path[0])
        rb->strlcpy(art_path, w->path, sizeof(art_path));
    else if (!art_track(w->seek))
        return true;        /* the album is gone from the database */
    static char from[MAX_PATH];
    rb->strlcpy(from, art_path, sizeof(from));
    static bool dec_up;
    boost(&dec_up, true);
    art_decoding = true;
    bool ok = art_decode(0, NULL, w->how);
    if (ok && (art_sig == was || (art_sig_was && art_sig_was == was)))
    {
        art_decoding = false;
        boost(&dec_up, false);
        if (art_sig != was)
            idx_put(w->key, v, art_sig, true);
        return true;
    }
    ast.again++;
    rb->strlcpy(art_path, from, sizeof(art_path));
    ok = ok && art_decode(ART_S, art_tmp, w->how);
    art_decoding = false;
    boost(&dec_up, false);
    art_forget(w->key);
    if (ok)
    {
        box_scale(art_tmp, ART_S, thumb_tmp, THUMB_S);
        ok = art_fd_idx >= 0 && art_store(IDX_SLOT(v));
    }
    if (ok)
        idx_put(w->key, v, art_sig, true);
    else
    {
        /* none any more: kept as such when that is an answer, else
           dropped from the file and looked for again next session */
        uint32_t ns = art_none && w->path[0] ? none_sig(w->path, w->how) : 0;
        idx_put(w->key, IDX_CHECKED, ns, art_fd_idx >= 0);
        art_arrival = NOW_US();     /* nothing comes in: the screen redraws for it */
    }
    return true;
}

/* ---------- the Music grid's covers ---------- */
/* The grid shows random albums. The UI thread fills a slot's seek and
   marks it wanted; this side turns the album's seek into its cover key
   and a track's path, loads the cover through the common cache (so the
   lists and the grid share entries), and leaves a 56 px tile in the pool.
   The bag holds the albums' seeks, sampled anew when it runs out. */
/* the loader's own result buffer: tcs_buf belongs to the UI thread's
   list builds, and a tagcache read can yield mid-walk */
static char hg_tcs[TAG_MAXLEN + 32];

/* the boot file read once, first of all the loader's work; later, the
   session's own grid written back for the next boot. The tiles go
   through art_scratch in one piece, so a cell changing hands mid-write
   cannot tear a tile. */
static bool hg_boot_job(void)
{
    if (!hg_boot_tried)
    {
        hg_boot_tried = true;
        struct gridhdr h;
        int fd = rb->open(ART_GRID, O_RDONLY);
        if (fd < 0)
            return false;
        int bytes = HGP_PX * sizeof(fb_data);
        if (rb->read(fd, &h, sizeof(h)) == sizeof(h)
            && h.magic == ART_MAGIC && h.size == HGP_S)
        {
            int n = MIN((int)h.n, HG_N);
            for (int s = 0; s < n; s++)
            {
                if (rb->read(fd, hgp_px + s * HGP_PX, bytes) != bytes)
                    break;
                hgp_key[s] = 0;
                hgp_state[s] = HGP_OK;
                hg_boot_n = s + 1;
            }
            hgp_gen++;
        }
        rb->close(fd);
        return true;
    }
    if (hg_save_want)
    {
        hg_save_want = false;
        fb_data *buf = (fb_data *)(void *)art_scratch;
        int n = 0;
        for (int k = 0; k < HG_N && n < HG_N; k++)
        {
            int s = hg_slot[k];
            if (s >= 0 && hgp_state[s] == HGP_OK)
                rb->memcpy(buf + n++ * HGP_PX, hgp_px + s * HGP_PX,
                           HGP_PX * sizeof(fb_data));
        }
        if (!n)
            return true;    /* nothing yet: last session's file stays */
        struct gridhdr h = { ART_MAGIC, HGP_S, (uint32_t)n };
        int fd = rb->open(ART_GRID, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        if (fd >= 0)
        {
            if (rb->write(fd, &h, sizeof(h)) != sizeof(h)
                || rb->write(fd, buf, n * HGP_PX * (int)sizeof(fb_data))
                   != n * HGP_PX * (int)sizeof(fb_data))
                h.n = 0;
            rb->close(fd);
            if (!h.n)
                rb->remove(ART_GRID);
            else
            {
                hg_saved_n = n;
                hg_saves++;
            }
        }
        return true;
    }
    return false;
}

/* every album's seek has the same chance of a bag slot; the spare bag
   fills while the other serves, and an empty walk (the database busy)
   leaves the serving one in place rather than starve the grid */
static void hg_fill_bag(void)
{
    struct tagcache_search tcs;
    int b = hg_bag_a ^ 1, n = 0, seen = 0;
    if (rb->tagcache_search(&tcs, tag_album))
    {
        while (rb->tagcache_get_next(&tcs, hg_tcs, sizeof(hg_tcs)))
        {
            seen++;
            if (n < HG_BAG)
                hg_bag[b][n++] = tcs.result_seek;
            else
            {
                int j = rb->rand() % seen;
                if (j < HG_BAG)
                    hg_bag[b][j] = tcs.result_seek;
            }
        }
        rb->tagcache_search_finish(&tcs);
    }
    if (n)
    {
        hg_bag_a = b;
        hg_bag_used = 0;
        hg_bag_n = n;
        hg_walks++;
        hg_albums = seen;
    }
    hg_bag_want = false;
}

/* the album's cover key, as the lists key it, and a track of it */
static uint32_t hg_resolve(int32_t seek)
{
    static char alb[TAG_MAXLEN], art[TAG_MAXLEN];
    struct tagcache_search tcs;
    if (!rb->tagcache_search(&tcs, tag_title))
        return 0;
    rb->tagcache_search_add_filter(&tcs, tag_album, seek);
    uint32_t key = 0;
    if (rb->tagcache_get_next(&tcs, hg_tcs, sizeof(hg_tcs))
        && rb->tagcache_retrieve(&tcs, tcs.idx_id, tag_filename,
                                 art_path, sizeof(art_path)))
    {
        if (!entry_tag(&tcs, tag_album, alb, sizeof(alb)))
            alb[0] = '\0';
        if (!entry_tag(&tcs, tag_albumartist, art, sizeof(art))
            && !entry_tag(&tcs, tag_artist, art, sizeof(art)))
            art[0] = '\0';
        key = album_key(alb, art);
        if (!key)       /* untagged: its folder's, as track_key does */
        {
            char *sl = rb->strrchr(art_path, '/');
            if (sl)
            {
                *sl = '\0';
                key = name_key(art_path) ^ 0x80000000u;
                *sl = '/';
            }
        }
    }
    rb->tagcache_search_finish(&tcs);
    return key;
}

static bool art_can(uint32_t key);

/* one wanted grid slot filled; false when none waits or the hold defers */
static bool hgp_job(void)
{
    if (hg_bag_want)
    {
        art_what = "the grid's album walk";
        hg_fill_bag();
        return true;
    }
    for (int s = 0; s < HGP_SLOTS; s++)
    {
        if (hgp_state[s] != HGP_WANT)
            continue;
        uint32_t key = hg_resolve(hgp_seek[s]);
        if (!key)
        {
            if (hgp_state[s] == HGP_WANT)   /* the cell may have let go */
                hgp_state[s] = HGP_NONE;
            hgp_gen++;
            return true;
        }
        if (!art_can(key))
            return false;
        int i = idx_find(key);
        if ((i < 0 || !(aidx[i].v & 1)) && !art_known_none(key))
        {
            /* through the common path: decoded once, cached for the
               lists too; art_path survives art_load as the want's path */
            art_load(key, hgp_seek[s], art_path, AH_SETTING, false);
            i = idx_find(key);
        }
        bool ok = false;
        if (i >= 0 && (aidx[i].v & 1) && art_fd_big >= 0)
        {
            int bytes = ART_PX * sizeof(fb_data);
            ok = rb->lseek(art_fd_big, (off_t)IDX_SLOT(aidx[i].v) * bytes,
                           SEEK_SET) >= 0
                 && rb->read(art_fd_big, art_tmp, bytes) == bytes;
            if (ok)
                box_scale(art_tmp, ART_S, hgp_px + s * HGP_PX, HGP_S);
        }
        /* a cell freed mid-load (its column left the screen) must not
           come back loaded and unheld: the slot stays free */
        if (hgp_state[s] == HGP_WANT)
        {
            hgp_key[s] = ok ? key : 0;
            hgp_state[s] = ok ? HGP_OK : HGP_NONE;
        }
        hgp_gen++;
        return true;
    }
    return false;
}

/* a cover in the cache is read back at any time; one to look for and
   decode waits for a still screen, and for a start from silence to have
   sounded: Now Playing asks for a new episode's own as the track is
   launched, seconds of disk against its first buffering */
static bool art_can(uint32_t key)
{
    if (idx_find(key) >= 0
        || (NOW_US() - ui_move_us >= T_ART_HOLD * 1000ul && !snd_req))
        return true;
    art_deferred = true;
    return false;
}

/* ---------- the full-size covers, ahead of their playing ---------- */
/* The albums' seeks, walked once a session and again when the database
   changes; each album in turn has its cover decoded at full size into the
   cache, off screen. A walk gone through to the end is remembered by the
   seeks' hash in the cache's header, so a later session does not look
   every album up again. */
static int32_t hf_seek[HERO_SLOTS];
static int hf_n, hf_i, hf_gen;
static bool hf_walked, hf_off;
static uint32_t hf_hash;
static long hf_retry;
static uint32_t hf_failed[8];   /* keys that gave nothing this session */
static int hf_nfail;
static int hf_filled;           /* covers added by the filling, for the log */
static bool sw_busy(void);

/* key's cover into the full-size cache; its 140 px one first when the
   covers' cache has none. False when there is nothing to do for it. */
static bool hx_fill(uint32_t key, int32_t seek, const char *path, int how)
{
    if (!key || art_known_none(key))
        return false;
    for (int i = 0; i < (int)ARRAYLEN(hf_failed); i++)
        if (hf_failed[i] == key)
            return false;
    if (idx_find(key) < 0)
        return art_load(key, seek, path, how, false);
    /* its 140 px one looked at first, the full-size one there or not: a
       source that changed has both decoded anew now, rather than the
       full-size one dropped as it comes on screen */
    static struct artwant w;    /* the loader's stack is small */
    want_set(&w, key, seek, path, how);
    if (art_check(&w))
        return true;
    if (hx_find(key) >= 0)
        return false;
    rb->strlcpy(art_path, w.path, sizeof(art_path));
    static bool dec_up;
    unsigned long t0 = NOW_US();
    boost(&dec_up, true);
    art_decoding = true;
    bool ok = art_decode(HERO_S, hero_tmp, how);
    art_decoding = false;
    boost(&dec_up, false);
    if (ok)
    {
        hst.dec++;
        hst.dec_max = MAX(hst.dec_max, NOW_US() - t0);
        /* a cache that cannot be written is not decoded for again */
        if (hx_store(key, hero_tmp))
            hf_filled++;
        else
            hf_off = true;
    }
    else
        hf_failed[hf_nfail++ % ARRAYLEN(hf_failed)] = key;
    return true;
}

/* one cover more in the full-size cache, while nothing is pressed and no
   panel's walk waits for a quiet disk. First what home's panels would
   start, the episode and the book they show; then the albums. */
static bool hx_fill_job(void)
{
    static char path[MAX_PATH];
    if (hf_off || NOW_US() - ui_input_us < HX_IDLE || sw_busy())
        return false;
    if (pod.path[0])
    {
        uint32_t show = pod.key, ep = ep_key(pod.path);
        rb->strlcpy(path, pod.path, sizeof(path));
        if (hx_fill(ep, -1, path, AH_EPISODE)
            || (art_known_none(ep) && hx_fill(show, -1, path, AH_SHOW)))
            return true;
    }
    if (bk.path[0])
    {
        uint32_t key = bk.key;
        rb->strlcpy(path, bk.path, sizeof(path));
        if (hx_fill(key, -1, path, AH_SHOW))
            return true;
    }
    /* the albums only into free slots: full, the filling would turn the
       cache over for ever */
    struct tagcache_stat *st = rb->tagcache_get_stat();
    if (!st || !st->ready || hx_n >= HERO_SLOTS)
        return false;
    if (!hf_walked || hf_gen != st->generation)
    {
        if (TIME_BEFORE(*rb->current_tick, hf_retry))
            return false;
        hf_retry = *rb->current_tick + 30 * HZ;
        struct tagcache_search tcs;
        int n = 0;
        uint32_t h = 2166136261u;
        if (rb->tagcache_search(&tcs, tag_album))
        {
            while (n < HERO_SLOTS && rb->tagcache_get_next(&tcs, hg_tcs, sizeof(hg_tcs)))
            {
                hf_seek[n++] = tcs.result_seek;
                h = (h ^ (uint32_t)tcs.result_seek) * 16777619u;
            }
            rb->tagcache_search_finish(&tcs);
        }
        if (!n)
            return false;       /* the database busy: later */
        hf_n = n;
        hf_hash = h ? h : 1;
        hf_gen = st->generation;
        hf_walked = true;
        hf_i = hf_hash == hx_done ? n : 0;
        return true;
    }
    for (int looked = 0; hf_i < hf_n && looked < 16; looked++)
    {
        uint32_t key = hg_resolve(hf_seek[hf_i]);
        if (hx_fill(key, hf_seek[hf_i], art_path, AH_SETTING))
            return true;
        if (++hf_i == hf_n && !hf_off && hx_done != hf_hash)
        {
            hx_done = hf_hash;
            int fi = hx_n ? rb->open(ART_HIDX, O_RDWR) : -1;
            if (fi >= 0)
            {
                hx_head(fi);
                rb->close(fi);
            }
        }
    }
    return hf_i < hf_n;
}

/* the next piece of work, most urgent first: the covers on screen, the
   thumbnails on screen, then the album list around its selection, unless
   Now Playing hides it */
static bool launch_job(void);

static bool art_job(void)
{
    art_deferred = false;
#ifndef SIMULATOR
    /* the drive woken for the loop (disk_up): its settle is this
       thread's wait, a sector read all it takes */
    if (disk_wake_want)
    {
#ifdef MAX_VARIABLE_LOG_SECTOR
        static unsigned char sector[MAX_VARIABLE_LOG_SECTOR] STORAGE_ALIGN_ATTR;
#else
        static unsigned char sector[SECTOR_SIZE] STORAGE_ALIGN_ATTR;
#endif
        int who = disk_wake_want;
        disk_wake_want = 0;
        if (!storage_disk_is_active())
        {
            /* at the interface's priority, as a cover the screen waits
               for: the power-up yields for the drive too */
            art_what = "the drive's wake";
            art_urgent(true);
            storage_read_sectors(IF_MD(0,) 0, 1, sector);
            art_urgent(false);
            disk_wakes[who - 1]++;
        }
        return true;
    }
#endif
    if (launch_job())
        return true;
    /* the grid's boot file: one read, before anything else, so home's
       Music panel starts full; its write-back is idle work */
    art_what = "the grid's file";
    if (!hg_boot_tried && hg_boot_job())
        return true;
    /* home's full-size cover: straight from its file when it is there,
       decoded only once the cache's cover is up */
    bool hw = hero_wanted && want_hero.key != hero.key && want_hero.key != hero_none
              && !art_known_none(want_hero.key);
    art_what = "a full-size cover read";
    if (hw && hero_load(&want_hero, false, false))
        return true;
    art_what = "a cover";
    for (int i = 0; i < n_want_big; i++)
    {
        struct artwant w = want_big[i];
        if (art_missing(bigs, BIG_SLOTS, w.key) && art_can(w.key)
            && art_load(w.key, w.seek, w.path, w.how, true))
            return true;
    }
    art_what = "a full-size cover decoded";
    if (hw && hero_load(&want_hero, true, false))
        return true;
    art_what = "a thumbnail";
    for (int i = 0; i < n_want_th; i++)
    {
        struct artwant w = want_th[i];
        if (art_missing(thumbs, THUMB_SLOTS, w.key) && art_can(w.key)
            && art_load(w.key, w.seek, w.path, w.how, false))
            return true;
    }
    /* the Music grid's tiles: ahead of the once-a-session checks, so the
       grid fills while home idles, still behind what the screen shows */
    art_what = "the grid";
    if (hgp_job() || hg_boot_job() || pp_job())
        return true;
    /* the covers on screen that came from the cache: still what their
       files hold? */
    art_what = "a cover's source checked";
    for (int i = 0; i < n_want_big; i++)
        if (art_check(&want_big[i]))
            return true;
    for (int i = 0; i < n_want_th; i++)
        if (art_check(&want_th[i]))
            return true;
    if (hero_wanted && art_check(&want_hero))
        return true;
    /* the playing track's hero, once, behind everything else; a hero
       on view for another key keeps the one buffer to itself. A start
       from silence goes first: its decode stole the disk from the first
       buffering and the sound came 2-3 s late (DIAG snd on device) */
    art_what = "the playing track's cover";
    if (hero_pre_want && !snd_req)
    {
        /* its own copy: the UI sets the next track's during the disk's
           waits, and the load must end on the key it began with */
        struct artwant w = hero_pre;
        if (w.key == hero_none || art_known_none(w.key))
        {
            /* an episode without a cover: its show's, as home draws it */
            if (hero_pre_show)
            {
                art_pin = hero_pre.key = hero_pre_show;
                hero_pre.how = AH_SHOW;
                hero_pre_show = 0;
            }
            else
                hero_pre_want = false;
            return true;
        }
        /* the cache's cover first, held by art_pin: home shows that one
           until the full-size one is in, never an empty panel behind a
           decode. Cached covers come at once; a decode cannot be
           interrupted and waits for a calm wheel, like the filling: one
           that overlapped the next start from silence held the disk,
           the sound 1.5-2 s late and the panel bare (DIAG snd on
           device) */
        bool calm = NOW_US() - ui_input_us >= HX_IDLE;
        if (art_missing(bigs, BIG_SLOTS, w.key)
            && (calm || idx_find(w.key) >= 0)
            && art_load(w.key, w.seek, w.path, w.how, true))
            return true;
        if (w.key == hero.key)
            hero_pre_want = false;
        else if (!hero_wanted || want_hero.key == w.key)
        {
            if (hero_load(&w, false, true))
                return true;
            if (calm && hero_load(&w, true, true))
                return true;    /* the next pass sees what came of it */
            /* no decode yet: a later pass, once the wheel is calm */
        }
    }
    art_what = "an artist's covers ahead";
    struct column *c = &cols[depth];
    if (!cols_busy && !np_open && c->kind == K_ALBUMS && c->nfilt)
        for (int d = 0, n = 0; d < c->count && n < ALBUM_AHEAD; d++)
            for (int sg = 1; sg >= -1 && n < ALBUM_AHEAD; sg -= 2)
            {
                int k = c->sel + sg * d;
                if (k < 0 || k >= c->count || (d == 0 && sg < 0))
                    continue;
                n++;
                uint32_t key = c->items[k].key;
                if (art_missing(bigs, BIG_SLOTS, key) && art_can(key)
                    && art_load(key, c->items[k].seek, c->items[k].file, AH_SETTING, true))
                    return true;
            }
    art_what = "a thumbnail ahead";
    if (!cols_busy && !np_open && c->kind == K_ALBUMS)
        for (int d = 1; d <= PREFETCH; d++)
            for (int sg = 1; sg >= -1; sg -= 2)
            {
                int k = c->sel + sg * d;
                if (k < 0 || k >= c->count)
                    continue;
                uint32_t key = c->items[k].key;
                int32_t seek = c->items[k].seek;
                if (art_missing(thumbs, THUMB_SLOTS, key) && art_can(key)
                    && art_load(key, seek, c->items[k].file, AH_SETTING, false))
                    return true;
            }
    art_what = "the filling";
    return hx_fill_job();
}

static void art_thread(void)
{
    struct queue_event ev;
    while (!art_quit)
    {
        unsigned long t0 = NOW_US();
        if (art_job())
        {
            /* in the way of a cover the screen still waits for */
            unsigned long dt = NOW_US() - t0;
            if (dt > aw_job_max && aw_waiting())
            {
                aw_job_max = dt;
                aw_job = art_what;
            }
            rb->yield();
            continue;
        }
        art_idle = true;
        /* poked during the pass (a launch, a cover asked as it ran):
           the wake would be lost in the wait, so pass again instead */
        if (!art_poked)
            rb->queue_wait_w_tmo(&art_q, &ev, art_deferred ? HZ / 10 : HZ / 4);
        art_poked = false;
        art_idle = false;
    }
}

static void art_poke(void)
{
    if (art_quit)
        return;
    if (art_idle && !art_poked)
        rb->queue_post(&art_q, 1, 0);
    art_poked = true;       /* remembered over a pass under way */
}

/* the drive, for a read the loop makes in the background (a panels'
   walk, home's counts). Powered down, its wake is ata_power_up's settle
   delays, ~0.6 s in the thread whose read finds it so: three freezes of
   that length in a boot on device, each walk having waited for the
   drive to go down before it began. Down, the loader thread is asked
   to wake it and the read waits for a later pass. */
static bool disk_ask(int who)
{
#ifndef SIMULATOR
    if (art_tid && !storage_disk_is_active())
    {
        if (who == DW_USER || !disk_wake_want)
            disk_wake_want = who;
        art_poke();
        return false;
    }
#else
    (void)who;
#endif
    return true;
}

static bool disk_up(void)
{
    return disk_ask(DW_LOOP);
}

/* the user back at the player (a button, the hold switch let go): what
   is pressed next reads the drive more often than not (a list, a queue,
   covers), and a drive that powered down behind a full audio buffer made
   that press wait its whole wake, 0.70 and 0.78 s measured on device. So
   the wake starts at the first sign, in the loader thread, and is under
   way or over when the read comes. Up, the drive is kept so while the
   buttons are in use, as the core's file browser and playing screen do. */
static void disk_for_user(void)
{
    if (disk_ask(DW_USER))
        storage_spin();
}

/* the database read off the disk while its RAM copy is on its way
   (boot, USB just gone, a rebuild): slow, and it contends with the load
   itself. The copy is waited out, a minute at most each time it goes. */
static bool ram_coming(void)
{
    static long since;          /* out since then; 0: in, or not wanted */
    if (!rb->global_settings->tagcache_ram || rb->tagcache_is_in_ram())
    {
        since = 0;
        return false;
    }
    if (!since)
        since = *rb->current_tick | 1;
    return TIME_BEFORE(*rb->current_tick, since + 60 * HZ);
}

static void hero_prefetch(void)
{
    static char last[MAX_PATH];
    struct mp3entry *id3 = playing_id3();
    if (!id3 || !id3->path[0] || !rb->strcmp(last, id3->path))
        return;
    rb->strlcpy(last, id3->path, sizeof(last));
    uint32_t key, show;
    track_cover(id3, &key, &show);
    if (!key)
        return;
    art_pin = key;
    if (key == hero.key)
        return;
    int how = is_book_file(id3->path) ? AH_SHOW
            : is_episode(id3->path) ? AH_EPISODE : AH_SETTING;
    want_set(&hero_pre, key, -1, id3->path, how);
    hero_pre_show = show;
    hero_pre_want = true;
    art_poke();
}

/* a frame starts: what it draws is what the loader works on next */
static void art_frame_begin(void)
{
    art_frame++;
    n_want_big = n_want_th = 0;
    hero_wanted = false;
}

static int art_fade(const struct artslot *s)
{
    unsigned long dt = now_us - s->t;
    return dt >= T_ART_FADE * 1000ul ? 256 : ease((int)(dt * 256 / (T_ART_FADE * 1000ul)));
}

static bool art_fading(void)
{
    return now_us - art_arrival < (T_ART_FADE + 40) * 1000ul;
}

/* a cover's pixels, NULL while it loads or when there is none: *none
   tells which. path: a track to look in instead of the album's tracks */
static const fb_data *art_get(uint32_t key, int32_t seek, const char *path, int how,
                              bool big, int *fade, bool *none)
{
    *none = !key;
    if (!key)
        return NULL;
    struct artslot *s = big ? bigs : thumbs;
    int i = slot_of(s, big ? BIG_SLOTS : THUMB_SLOTS, key);
    if (i >= 0)
    {
        s[i].used = art_frame;
        *fade = art_fade(&s[i]);
        /* from the cache and not yet checked this session: wanted, for
           the loader to look at its source */
        int x = idx_find(key);
        if (x >= 0 && (aidx[x].v & 1) && !(aidx[x].v & IDX_CHECKED))
        {
            if (big && n_want_big < (int)ARRAYLEN(want_big))
                want_set(&want_big[n_want_big++], key, seek, path, how);
            else if (!big && n_want_th < WANT_THUMBS)
                want_set(&want_th[n_want_th++], key, seek, path, how);
            art_poke();
        }
        return (big ? big_px + i * ART_PX : thumb_px + i * THUMB_PX);
    }
    if (art_known_none(key))
    {
        /* an earlier session's answer, not yet looked at in this one:
           wanted, for the loader to see whether it stands */
        if (!(aidx[idx_find(key)].v & IDX_CHECKED))
        {
            if (big && n_want_big < (int)ARRAYLEN(want_big))
                want_set(&want_big[n_want_big++], key, seek, path, how);
            else if (!big && n_want_th < WANT_THUMBS)
                want_set(&want_th[n_want_th++], key, seek, path, how);
            art_poke();
        }
        *none = true;
        return NULL;
    }
    if (big && n_want_big < (int)ARRAYLEN(want_big))
        want_set(&want_big[n_want_big++], key, seek, path, how);
    else if (!big && n_want_th < WANT_THUMBS)
        want_set(&want_th[n_want_th++], key, seek, path, how);
    aw_ask(key);
    art_poke();
    return NULL;
}

/* a cover and its key; with ukey, an episode's: without a cover of its
   own it shows its show's (ukey), which also stays under its own while
   that fades in */
struct cover { const fb_data *px, *under; uint32_t key, ukey; int fade, ufade; bool none; };
static void cover_get(uint32_t key, uint32_t ukey, int32_t seek, const char *path, int how,
                      bool big, struct cover *c)
{
    c->under = NULL;
    c->key = key;
    c->ukey = ukey;
    c->fade = c->ufade = 256;
    c->px = art_get(key, seek, path, how, big, &c->fade, &c->none);
    if (!ukey || (c->px && c->fade == 256))
        return;
    bool sn;
    c->under = art_get(ukey, seek, path, AH_SHOW, big, &c->ufade, &sn);
    if (c->px)
        return;
    c->px = c->under;
    c->key = ukey;
    c->fade = c->ufade;
    c->none = sn;
    c->under = NULL;
}

/* home's cover at full size, NULL until it is in */
static const fb_data *hero_get(uint32_t key, int32_t seek, const char *path, int how,
                               int *fade)
{
    if (!key)
        return NULL;
    if (hero.key == key)
    {
        *fade = art_fade(&hero);
        return hero_px;
    }
    want_set(&want_hero, key, seek, path, how);
    hero_wanted = true;
    art_poke();
    return NULL;
}

/* the loader's memory, taken from the start of the interface's */
static void art_carve(char **buf, size_t *size)
{
    char *p = *buf;
    aidx = (struct idxent *)(void *)p;      p += IDX_MAX * sizeof(struct idxent);
    hx = (uint32_t *)(void *)p;             p += HERO_SLOTS * sizeof(uint32_t);
    thumb_px = (fb_data *)(void *)p;        p += THUMB_SLOTS * THUMB_PX * sizeof(fb_data);
    big_px = (fb_data *)(void *)p;          p += BIG_SLOTS * ART_PX * sizeof(fb_data);
    art_tmp = (fb_data *)(void *)p;         p += ART_PX * sizeof(fb_data);
    thumb_tmp = (fb_data *)(void *)p;       p += THUMB_PX * sizeof(fb_data);
    scaled_px = (fb_data *)(void *)p;       p += ART_PX * sizeof(fb_data);
    hero_px = (fb_data *)(void *)p;         p += HERO_PX * sizeof(fb_data);
    hero_tmp = (fb_data *)(void *)p;        p += HERO_PX * sizeof(fb_data);
    hgp_px = (fb_data *)(void *)p;          p += HGP_SLOTS * HGP_PX * sizeof(fb_data);
    p = (char *)(((uintptr_t)p + 15) & ~(uintptr_t)15);
    art_scratch = p;                        p += ART_SCRATCH;
    *size -= p - *buf;
    *buf = p;
    art_quit = true;
}

/* the cache opens and the loader starts: on the way in */
static void art_start(void)
{
    if (!art_quit)
        return;
    art_quit = art_poked = false;
    art_open();
    hx_open();
    ui_input_us = NOW_US();
    rb->queue_init(&art_q, false);
    art_tid = rb->create_thread(art_thread, art_stack, sizeof(art_stack), 0,
                                "covers" IF_PRIO(, PRIORITY_BACKGROUND)
                                IF_COP(, CPU));
    art_idle = !art_tid;    /* no thread: nothing will come, nothing to wait for */
}

/* the loader stops and the cache closes: on the way out, and before the
   disk goes over to USB */
static void art_exit(void)
{
    if (art_quit)
        return;
    art_quit = true;
    if (art_tid)
    {
        rb->queue_post(&art_q, 1, 0);
        rb->thread_wait(art_tid);
    }
    rb->queue_delete(&art_q);
    art_close();
}

static void art_log(int fd)
{
    rb->fdprintf(fd, "grid: %d tiles from the boot file, %d in the last save"
                     " (%d saves), %d bag walks (%d albums), %d slots swept\n",
                 hg_boot_n, hg_saved_n, hg_saves, hg_walks, hg_albums,
                 hg_swept);
    rb->fdprintf(fd, "panels: %srestored at boot, %d saves\n",
                 pp_boot ? "" : "not ", pp_saves);
    rb->fdprintf(fd, "covers on screen: longest wait %lu.%lu ms for one in the cache (at up=%lds;"
                     " %d of half a second and more), %lu.%lu ms for one to decode; the"
                     " loader's longest job in the way: %s, %lu.%lu ms\n",
                 MS(aw_max[1]), aw_max_up, aw_late, MS(aw_max[0]), aw_job, MS(aw_job_max));
    rb->fdprintf(fd, "full-size covers: %d in the cache, %d added by the filling"
                     " (album %d of %d%s), %d read (max %lu.%lu ms), %d decoded"
                     " (max %lu.%lu ms), %d written (max %lu.%lu ms), %d not\n",
                 hx_n, hf_filled, hf_i, hf_n, hf_off ? ", stopped" : "",
                 hst.rd, MS(hst.rd_max), hst.dec, MS(hst.dec_max),
                 hst.st, MS(hst.st_max), hst.st_bad);
    struct tagcache_stat *ts = rb->tagcache_get_stat();
    static const char *const commits[] = {
        "none yet", "written", "nothing new", "no buffer, next boot",
        "buffer too small, next boot", "cancelled", "failed" };
    rb->fdprintf(fd, "database: auto update %s, %d scans changed it, %d redone, "
                 "%d rebuilds\n",
                 rb->global_settings->tagcache_autoupdate ? "on" : "off",
                 ts->generation, db_regens, ts->rebuilds);
    rb->fdprintf(fd, "database: %d scans, last %ld ms; commit %s, "
                 "buffer %ld KB%s%s (%ld KB wanted)\n",
                 ts->scans, ts->scan_ticks * (1000 / HZ),
                 commits[ts->commit_result], ts->commit_buffer / 1024,
                 ts->commit_playing ? " beside playback" : "",
                 ts->commit_ram ? ", the RAM copy's" : "",
                 ts->commit_needed / 1024);
    /* the last load's outcome, not whether the copy is in RAM now: the
       log is written on USB, which the database has often seen first,
       freeing the copy for the files to change */
    static const char *const phases[] = {
        "idle", "boot commit", "deleted check", "scan", "commit",
        "searches wait", "dircache wait", "RAM load", "audio hold" };
    rb->fdprintf(fd, "database: now %s for %ld s (commit step %d/%d); "
                 "last full scan ms: boot commit %ld, deleted check %ld, scan %ld, commit %ld, "
                 "searches wait %ld, dircache wait %ld, RAM load %ld, "
                 "audio hold %ld (%d holds)\n",
                 phases[ts->phase], (*rb->current_tick - ts->phase_tick) / HZ,
                 ts->commit_step, tagcache_get_max_commit_step(),
                 ts->last_ticks[1] * (1000 / HZ), ts->last_ticks[2] * (1000 / HZ),
                 ts->last_ticks[3] * (1000 / HZ), ts->last_ticks[4] * (1000 / HZ),
                 ts->last_ticks[5] * (1000 / HZ), ts->last_ticks[6] * (1000 / HZ),
                 ts->last_ticks[7] * (1000 / HZ),
                 ts->last_ticks[8] * (1000 / HZ), ts->last_holds);
    static const char *const unready[] = {
        "never", "tag file open", "tag header", "master open", "RAM load",
        "removed" };
    rb->fdprintf(fd, "database: last scan %d same, %d changed, %d new, %d not "
                 "looked up (not ready), %d checked for removal; ready dropped "
                 "%d times, last: %s (tag %d, rc %d), ready now %s\n",
                 ts->scan_same, ts->scan_changed, ts->scan_new, ts->scan_unready,
                 ts->deleted_lookups,
                 ts->unready_count, unready[ts->unready_why], ts->unready_tag,
                 ts->unready_rc, ts->ready ? "yes" : "no");
    rb->fdprintf(fd, "database: %d column loads deferred while it worked\n",
                 db_defers);
    static const char *const rams[] = {
        "none tried", "loaded", "no memory", "read failed" };
    /* the block is the last one given, kept or not since: what it left
       the database to grow by is the difference */
    rb->fdprintf(fd, "database: RAM copy %s, %d loads, last %s; it takes %ld KB",
                 rb->global_settings->tagcache_ram ? "on" : "off",
                 ts->ram_loads, rams[ts->ram_result], ts->ram_wanted / 1024);
    if (ts->ram_block)
        rb->fdprintf(fd, ", in a %ld KB block (%ld KB to grow)\n",
                     ts->ram_block / 1024,
                     (ts->ram_block - ts->ram_wanted) / 1024);
    else if (ts->ram_result == TC_RAM_NOMEM)
        rb->fdprintf(fd, ", got no block (%ld KB free then)\n",
                     ts->ram_free / 1024);
    else
        rb->fdprintf(fd, "\n");
    rb->fdprintf(fd, "database: files looked up by path: %d on the RAM copy, %d not in it, %d by"
                     " reading the filename tag on disk\n",
                 ts->find_ram, ts->find_none, ts->find_disk);
    rb->fdprintf(fd, "list loads, slowest ms with the drive up / down as they began (loads):");
    for (int k = 0; k <= K_LANGS; k++)
        if (loadstats[k].n && load_names[k])
            rb->fdprintf(fd, " %s %lu.%lu / %lu.%lu (%d);", load_names[k],
                         MS(loadstats[k].up_us), MS(loadstats[k].down_us), loadstats[k].n);
    rb->fdprintf(fd, "\n");
    rb->fdprintf(fd, "\ncovers: %d decoded (max %lu.%lu ms, total %lu.%lu ms), %d without art, "
                     "%d read from the cache (max %lu.%lu ms, avg %lu.%lu ms), %d in the index, "
                     "%d found changed at their source\n",
                 ast.dec, MS(ast.dec_max), MS(ast.dec_sum), ast.none,
                 ast.rd, MS(ast.rd_max), MS(ast.rd ? ast.rd_sum / ast.rd : 0), aidx_n,
                 ast.again);
    rb->fdprintf(fd, "covers without art: %d known from earlier sessions, %d found still so, "
                     "%d looked for again; longest lookup that found none %lu.%lu ms; "
                     "%d files read looking for an embedded picture\n",
                 ast.kept, ast.same, ast.redo, MS(ast.none_max), ast.probed);
    if (snd_n)
        rb->fdprintf(fd, "sound: %d starts, the press or the silence to the first sample: "
                     "last %lu ms, max %lu ms\n",
                     snd_n, snd_last_ms, snd_max_ms);
    for (int i = MAX(0, snd_n - SND_KEPT); i < snd_n; i++)
    {
        const struct snd_start *s = &snd_log[i % SND_KEPT];
        rb->fdprintf(fd, "  up=%us %s %s, drive %s: %u ms", s->up_s,
                     s->how == 'l' ? "launch" : s->how == 'r' ? "resume" : "queue",
                     s->over ? "over a track" : "from silence",
                     s->disk ? "up" : "down", s->ms);
        if (s->pass_ms)
            rb->fdprintf(fd, ", its pass %u ms", s->pass_ms);
        rb->fdprintf(fd, "\n");
    }
    if (launch_max_ms)
        rb->fdprintf(fd, "launch: the queue made and its track started under the opening: "
                     "last %lu ms, max %lu ms\n", launch_last_ms, launch_max_ms);
}

/* one keyed line for tools/ipod6g/verdict.sh; budgets.conf names the
   keys it judges, the rest ride along as context */
static void budget_log(int fd, int resets)
{
    unsigned long wd_worst = 0, gap_worst = 0;
    for (int i = 0; i < WD_N; i++)
        if (wds[i].work_us > wd_worst)
            wd_worst = wds[i].work_us;
    for (int i = 0; i < nsessions; i++)
        if (sessions[i].max_gap_us > gap_worst)
            gap_worst = sessions[i].max_gap_us;
    struct tagcache_stat *ts = rb->tagcache_get_stat();
    rb->fdprintf(fd, "budget v1: freezes=%d freeze_worst_ms=%lu gap_max_ms=%lu"
                 " sound_starts=%d sound_max_ms=%lu launch_max_ms=%lu"
                 " cover_wait_max_ms=%lu cover_late=%d ready_drops=%d"
                 " deferred=%d drive_resets=%d scan_last_ms=%ld\n",
                 wd_count, wd_worst / 1000, gap_worst / 1000,
                 snd_n, snd_max_ms, launch_max_ms,
                 aw_max[1] / 1000, aw_late, ts->unready_count,
                 db_defers, resets, ts->scan_ticks * (1000 / HZ));
}

/* how much of pixel [p, p + 256) the span [a, b) covers, 1/256 units */
static int cover_of(int p, int a, int b)
{
    return clampi(MIN(p + 256, b) - MAX(p, a), 0, 256);
}

/* the square scaled into the rectangle (1/256 px) over the pixels
   [x0, x1) x [y0, y1) of dst, whose origin is the screen's: centred and
   cropped to fill, sampled bilinearly at 1/32 px, the edge pixels weighted
   by how much of them the rectangle covers */
static void scale_cover(const fb_data *src, int s, fb_data *dst, int dstride,
                        int x0, int x1, int y0, int y1,
                        int x8, int y8, int w8, int h8, int32_t k, int alpha)
{
    int xc = x8 + w8 / 2, yc = y8 + h8 / 2;
    const int32_t lim = (s - 1) << 16;
    int32_t u0 = (s << 15) - 32768 + (int32_t)(((int64_t)(x0 * 256 + 128 - xc) * k) >> 8);
    int32_t v = (s << 15) - 32768 + (int32_t)(((int64_t)(y0 * 256 + 128 - yc) * k) >> 8);
    for (int y = y0; y < y1; y++, v += k)
    {
        int32_t vc = clampi(v, 0, lim);
        int sy0 = vc >> 16, fy = (vc >> 11) & 31, sy1 = MIN(sy0 + 1, s - 1);
        const fb_data *r0 = src + sy0 * s, *r1 = src + sy1 * s;
        int ay = alpha * cover_of(y * 256, y8, y8 + h8) / 256;
        fb_data *d = dst + y * dstride;
        int32_t u = u0;
        for (int x = x0; x < x1; x++, u += k)
        {
            int32_t uc = clampi(u, 0, lim);
            int sx0 = uc >> 16, fx = (uc >> 11) & 31, sx1 = MIN(sx0 + 1, s - 1);
            uint32_t t = ((spread(r0[sx0]) * (32 - fx) + spread(r0[sx1]) * fx) >> 5) & M_GRB;
            uint32_t b = ((spread(r1[sx0]) * (32 - fx) + spread(r1[sx1]) * fx) >> 5) & M_GRB;
            uint32_t c = ((t * (32 - fy) + b * fy) >> 5) & M_GRB;
            int a = ay;
            if (x == x0 || x == x1 - 1)
                a = a * cover_of(x * 256, x8, x8 + w8) / 256;
            put_px(d + x, c, a * 32 / 256);
        }
    }
}

/* so a cover at rest is scaled once */
static int scaled_w, scaled_h;

/* a cover drawn into a rectangle given in 1/256 px. On whole pixels at the
   square's own scale it is a plain copy; on whole pixels at another scale
   (Now Playing at rest) it is scaled once and then copied; only a cover on
   the move is scaled every frame. */
static void blit_cover(const fb_data *src, int s, uint32_t key, int x8, int y8, int w8, int h8,
                       int alpha)
{
    if (w8 <= 0 || h8 <= 0 || alpha <= 0)
        return;
    unsigned long t0 = NOW_US();
    int32_t k = (int32_t)(((int64_t)s << 24) / MAX(w8, h8));   /* src px per px, 16.16 */
    bool whole = !((x8 | y8 | w8 | h8) & 255);
    int w = w8 >> 8, h = h8 >> 8;
    if (whole && k == 65536)
        blit(src + (s - h) / 2 * s + (s - w) / 2, s,
             x8 >> 8, y8 >> 8, w, h, alpha);
    else if (whole && s == ART_S && w <= ART_S && h <= ART_S)
    {
        if (scaled_key != key || scaled_w != w || scaled_h != h)
        {
            scale_cover(src, s, scaled_px, w, 0, w, 0, h, 0, 0, w8, h8, k, 256);
            scaled_key = key;
            scaled_w = w;
            scaled_h = h;
        }
        blit(scaled_px, w, x8 >> 8, y8 >> 8, w, h, alpha);
    }
    else
    {
        int x0 = MAX(x8 >> 8, bl_x0), x1 = MIN((x8 + w8 + 255) >> 8, bl_x1);
        int y0 = MAX(y8 >> 8, bl_y0), y1 = MIN((y8 + h8 + 255) >> 8, bl_y1);
        if (x0 < x1 && y0 < y1)
            scale_cover(src, s, fb, fb_stride, x0, x1, y0, y1, x8, y8, w8, h8, k, alpha);
    }
    us_art += NOW_US() - t0;
}

/* ---------- home layout ---------- */
/* the menu on the left half, the selected entry in a taller row; the
   panel on the right half shows what the entry holds */
#define HOME_LX     16      /* labels' block, left edge */
#define HROW_SEL_H  ROW_H   /* the selected entry keeps its row: only its type changes */
#define HPANEL_X    160
#define HP_SLIDE    24      /* a panel's content travels this far as it changes */
#define HART_X      (HPANEL_X + 10)
#define HART_Y      50

static int home_top(void)
{
    int total = ROW_H * (hcol.count - 1) + HROW_SEL_H;
    return SB_H + (LCD_HEIGHT - SB_H - total) / 2;
}

/* the bell: how far in a label sits, by its distance from the selection
   (1/256 rows); returns 1/256 px */
static int home_indent(int d)
{
    static const unsigned char bell[4] = { 12, 10, 6, 2 };
    if (!HOME_BELL)
        return 0;
    if (d < 0)
        d = -d;
    int i = d >> 8;
    if (i >= 3)
        return bell[3] * 256;
    return bell[i] * 256 + (bell[i + 1] - bell[i]) * (d & 255);
}

/* where the selected label rests: what a section's title grows from */
static void home_label_at(int k, int *x, int *y)
{
    *x = HOME_LX + home_indent(0) / 256;
    *y = home_top() + k * ROW_H + (HROW_SEL_H - font_h[F_HOME]) / 2;
}

/* ---------- what each level shows ---------- */
/* from level 2 on, one full-width list: an artist's albums, an album's or a
   genre's tracks; a settings panel, a show's episodes and an empty page
   take the screen from level 1 */
/* Add Tracks' exit menu, on MENU over the library's root: the level it
   opens on keeps the picker's own header and title, and the root stays
   off the screen, so only the menu moves */
static bool at_exit(int d)
{
    return addt.on && d == 1 && cols[0].kind == K_ROOT && cols[1].kind == K_MENU;
}

static bool wide_at(int d)
{
    if (cols[d].kind == K_MENU)
        return false;
    return d >= 2 || (d == 1 && (cols[1].kind == K_PANEL || cols[1].kind == K_EPISODES
                                 || cols[1].kind == K_PLTRACKS || cols[1].kind == K_SOON
                                 || cols[1].kind == K_CHAPTERS));
}
/* level 1 named in the title, after its section's name: a settings
   category, Podcasts' In Progress */
static bool subtitled(void)
{
    return section == H_SETTINGS || (section == H_PODCASTS && ip_list(&cols[1]));
}
/* the title stays on: always beside columns; over a settings panel and
   In Progress too, where their name follows the section's */
static bool titled(int d)
{
    if (cols[d].kind == K_MENU)
        return at_exit(d);  /* the row it is for heads it, the picker's own does */
    return !wide_at(d) || (d == 1 && subtitled());
}
static bool sets_morph;     /* this frame a category's label is the title's */
/* this frame the stack's covers fly, bit k the one of row k */
static int stack_pair;
/* the cover shows with an artist's albums, with an album's tracks, with
   a show's episodes and with a book's chapters */
static bool art_at(int d)
{
    return (d >= 2 && (cols[d].kind == K_ALBUMS
                       || (cols[d].kind == K_TRACKS && cols[d].filt_tag[0] == tag_album)))
           || (d >= 1 && ((cols[d].kind == K_EPISODES && cols[d].show)
                          || cols[d].kind == K_CHAPTERS));
}
/* Add Tracks' two-pane level: one full-width header line under the
   title, both panes kept below. The left texts and the rows can never
   meet. */
static bool at_pane(int d)
{
    return addt.on && d == 1 && cols[0].kind == K_ROOT && !wide_at(1)
           && cols[1].kind != K_MENU;
}

/* ---------- header blocks ---------- */
/* under the title on levels 0-1; deeper the title is gone and the name
   heads the screen in the headline font */
static int hdr_y(int d) { return titled(d) ? HDR_Y : HDR_Y2; }
static bool root_pair(int d);
static int root_lab_w(void);
/* the longest word of a text: no block of it can be narrower */
static int word_w(const char *s, int f)
{
    char w[64];
    int best = 0;
    while (*s)
    {
        const char *e = s;
        while (*e && *e != ' ')
            e++;
        int n = MIN((int)(e - s), (int)sizeof(w) - 1);
        rb->memcpy(w, s, n);
        w[n] = '\0';
        best = MAX(best, text_w(w, f));
        s = *e ? e + 1 : e;
    }
    return best;
}
static int hdr_w(int d)
{
    if (d == 0 || at_pane(d) || at_exit(d))
        return LCD_WIDTH - 2 * HOME_X;
    if (art_at(d))
        return ART2_X - HOME_X - 8;
    if (root_pair(d))
        return root_lab_w();    /* beside the root: as narrow as its labels */
    return wide_at(d) || cols[d].kind == K_MENU ? LCD_WIDTH - 2 * HOME_X
                                                : ACTIVE_X - HOME_X - 12;
}
static int lead(int f) { return font_h[f] - LEAD_CUT; }    /* line step inside a block */
/* Add Tracks' levels from 2 on: the count at the top, the name under it,
   its last line on the list, room kept for two and a detail line */
static bool addt_deep(int d) { return hdrs[d].apart && wide_at(d); }
static int addt_top(void)
{
    return MAX(ART2_Y + ART2_H + 4,
               HDR_Y2 + font_h[F_SUB] + 8 + 2 * lead(F_HEAD) + font_h[F_SUB] + 8);
}
/* the name and its detail, the count aside */
static int name_h(const struct header *h)
{
    int y = h->lines * lead(h->font);
    if (h->sub[0])
        return y + font_h[F_SUB];
    return h->lines ? y - lead(h->font) + font_h[h->font] : 0;
}
static int hdr_bottom(int d)
{
    const struct header *h = &hdrs[d];
    if (!h->lines && !h->count[0])
        return TITLE_Y + font_h[F_TITLE];
    int y = hdr_y(d) + h->lines * lead(h->font);
    if (h->sub[0])
        y += lead(F_SUB);
    return y + font_h[F_SUB];
}
static int hdr_top(int d)
{
    return addt_deep(d) ? addt_top() - 8 - name_h(&hdrs[d]) : hdr_y(d);
}
static int count_y(int d)
{
    return addt_deep(d) ? HDR_Y2 : hdr_bottom(d) - font_h[F_SUB];
}

static void set_header(int d, const char *ctx, const char *sub, const char *count)
{
    struct header *h = &hdrs[d];
    h->font = titled(d) ? F_LIST : F_HEAD;
    int hw = hdr_w(d);
    /* beside the root the block is as narrow as the labels and the count
       under it need. Its context line keeps its line while it is no
       wider than the labels' own box, and is broken at a space past
       that; a word wider still widens the block, never cut */
    if (root_pair(d))
    {
        int keep = root_lab_w() + SEL_INDENT + 2 * TEXT_INSET;
        hw = MAX(hw, text_w(count, F_SUB));
        hw = MAX(hw, MAX(word_w(ctx, h->font), word_w(sub, F_SUB)));
        if (text_w(ctx, h->font) <= MAX(hw, keep))
            hw = MAX(hw, text_w(ctx, h->font));
    }
    wrap2(ctx, h->font, hw, h->ctx, &h->lines, NULL);
    rb->strlcpy(h->sub, fitted(sub, fit_len(sub, F_SUB, hw)), sizeof(h->sub));
    rb->strlcpy(h->count, count, sizeof(h->count));
    h->busy = h->hot = h->apart = false;
}

/* ---------- layout per level ---------- */
/* Music's root beside a list: two columns, the root's labels flushed
   right against the screen's left edge */
static bool root_pair(int d)
{
    return d == 1 && cols[0].kind == K_ROOT && !wide_at(1) && !at_exit(1);
}

/* the width the root's labels need, bold as the selected row draws them */
static int root_lab_w(void)
{
    const struct column *c = &cols[0];
    int w = 0;
    for (int k = 0; k < c->count; k++)
        if (c->items[k].name)
            w = MAX(w, text_w(c->items[k].name, F_LISTB));
    return w;
}

/* what the header block above the root takes, its lines already broken
   to hdr_w(): where it is full width, under the title, nothing */
static int hdr_nat(int d)
{
    const struct header *h = &hdrs[d];
    if (at_pane(d))
        return 0;
    int w = 0;
    for (int l = 0; l < h->lines; l++)
        w = MAX(w, text_w(h->ctx[l], h->font));
    if (h->sub[0])
        w = MAX(w, text_w(h->sub, F_SUB));
    if (h->count[0])
        w = MAX(w, text_w(h->count, F_SUB) + (h->busy ? 8 + HDR_BAR_W : 0));
    return w;
}

/* the left column of a two-column level: the widest of its labels and of
   the header block over them, the block's left edge where the title's is;
   its labels are flushed right against its own edge */
static int root_w(int d)
{
    return HOME_X + MAX(root_lab_w(), hdr_nat(d)) + TEXT_INSET;
}

/* where the active list starts: against the left column, which the
   header no longer reaches past */
static int act_x(int d)
{
    return root_pair(d) ? root_w(d) + 16 : ACTIVE_X;
}

/* fol: 256 = the list rests at its top and only scrolls once the
   selection passes the focus line */
struct slotpos { int x, w, top, focus, anchor, fol, pas; };

/* a passive list's selection lands on the active list's row grid */
static int grid_focus(int top, int selh)
{
    int f = FOCUS_Y;
    while (f - ROW_H - selh / 2 >= top)
        f -= ROW_H;
    while (f - selh / 2 < top)
        f += ROW_H;
    return f;
}

static int list_top(int d)
{
    if (addt_deep(d))
        return addt_top();
    return MAX(hdr_bottom(d) + 8, art_at(d) ? ART2_Y + ART2_H + 4 : 0);
}

/* the root rests at its top, its selection moving down it, and it keeps
   that place once it is passive: so the two-list level hangs on its
   grid, the list beside it taking the root's first row as its focus
   line, and nothing slides vertically as the level opens */
static int root_top(int d) { return hdr_bottom(d) + 4; }
static int root_focus(int d) { return root_top(d) + 4 + row_sel(&cols[0]) / 2; }

static struct slotpos slot(int i, int d)
{
    struct slotpos s;
    int ptop = hdr_bottom(d) + 6;
    s.w = i == 0 ? ROOT_W : COL_W;
    s.top = SB_H;
    s.focus = FOCUS_Y;
    s.anchor = 256;             /* selection centred on the focus line */
    s.fol = 0;
    s.pas = i < d ? 256 : 0;    /* passive: labels flushed right */
    if (i < d)
    {
        s.top = ptop;
        s.focus = grid_focus(ptop, row_sel(&cols[i]));
        if (root_pair(d) && i == 0)
        {
            /* as wide as its words, against the screen's left edge */
            s.w = root_w(d);
            s.x = 0;
            s.top = root_top(d);
            s.anchor = 0;
        }
    }
    if (d == 0)
    {
        s.x = i == 0 ? HOME_X : LCD_WIDTH + 8;
        if (i == 0)
            s.top = root_top(0);
        if (i == 0 && (cols[0].kind == K_SHOWS || cols[0].kind == K_PLAYLISTS
                       || cols[0].kind == K_BOOKS))
        {
            /* the shows, the playlists, the books: wide, scrolling once
               the selection is down */
            s.x = LIST_L;
            s.w = LIST_R - s.x;
            s.focus = WIDE_FOCUS;
            s.fol = 256;
        }
        else if (i == 0)
            s.anchor = 0;       /* the root stays put, its selection moves */
        return s;
    }
    if (wide_at(d))
    {
        /* one list, full width under the header and the cover */
        if (i == d)
        {
            s.x = LIST_L;
            s.w = LIST_R - s.x;
            s.top = list_top(d);
            s.focus = WIDE_FOCUS;
            s.fol = 256;
        }
        else
            s.x = -(COL_W + 16) - COL_STEP * (d - 1 - i);
        return s;
    }
    if (i == d)
    {
        s.x = act_x(d);
        s.w = LIST_R - s.x;     /* the room the root freed, up to the margin */
        if (root_pair(d))
            s.focus = root_focus(d);
        if (cols[d].kind == K_MENU || at_pane(d))
            s.top = ptop;   /* its rows pass under the header, not over it */
    }
    else if (i < d && !(root_pair(d) && i == 0))
        s.x = at_exit(d) ? -(COL_W + 16) - COL_STEP * (d - 1 - i)
                         : PASSIVE_X - COL_STEP * (d - 1 - i);
    else if (i > d)
        s.x = LCD_WIDTH + 8;
    return s;
}

static void art_rect(int d, int *x, int *y, int *w, int *h)
{
    *x = art_at(d) ? ART2_X : LCD_WIDTH;
    *y = ART2_Y;
    *w = LCD_WIDTH - ART2_X;
    *h = ART2_H;
}

/* the episodes whose covers the last scenes showed (seek -4): the one
   selected and the one before, which a transition may still draw */
struct epart { uint32_t key; char path[MAX_PATH]; };
static struct epart ep_arts[2];
static int ep_art_last;

static const struct epart *ep_art_of(uint32_t key)
{
    for (int i = 0; i < 2; i++)
        if (ep_arts[i].key == key)
            return &ep_arts[i];
    return NULL;
}

/* the album the browser's cover shows at level d: the one selected among
   an artist's albums, or the one whose tracks are listed; for a show's
   episodes, the selected one's (seek -4) standing on the show's (ukey),
   else the show's (seek -3), as a book's is for its chapters */
static void art_of_level(int d, uint32_t *key, int32_t *seek, uint32_t *ukey)
{
    const struct column *c = cols[d].kind == K_ALBUMS ? &cols[d] : &cols[d - 1];
    *key = 0;
    *seek = 0;
    *ukey = 0;
    if (cols[d].kind == K_CHAPTERS)
    {
        *key = cols[d].show;
        *seek = -3;
    }
    else if (cols[d].kind == K_EPISODES)
    {
        const struct column *e = &cols[d];
        *key = e->show;
        *seek = -3;
        const char *f = e->show && e->count > 0 ? e->items[e->sel].file : NULL;
        if (!f)
            return;
        *key = ep_key(f);
        *seek = -4;
        *ukey = e->show;
        if (!ep_art_of(*key))
        {
            ep_art_last ^= 1;
            struct epart *a = &ep_arts[ep_art_last];
            a->key = *key;
            rb->strlcpy(a->path, f, sizeof(a->path));
        }
    }
    else if (c->count > 0 && c->kind == K_ALBUMS)
    {
        *key = c->items[c->sel].key;
        *seek = c->items[c->sel].seek;
    }
}

static struct mp3entry *playing_id3(void);

static int sb_width(int d) { return art_at(d) ? ART2_X : LCD_WIDTH; }
static void title_of(int d, const char **pre, const char **name);
/* off the screen, a long one too: "Podcasts In Progress" under a menu */
static int title_x(int d)
{
    if (d == 0 || at_pane(d) || at_exit(d))
        return HOME_X;
    if (titled(d))
        return HOME_X - TITLE_STEP;
    const char *pre, *name;
    title_of(d, &pre, &name);
    return MIN(-240, -(text_w(pre, F_TITLE) + text_w(name, F_TITLE)));
}

/* ---------- scene graph ---------- */
/* A screen is a list of nodes with stable ids, emitted in drawing order.
   A transition pairs the nodes of the scene it leaves with those of the
   scene it enters and interpolates each pair; a node on one side only
   enters (or leaves) through a preset: an offset, a fade, a stagger. */
/* ND_BART is the browser's cover while the sheet is on its way out: it has
   to stay under the sheet. ND_ART is the one that flies, over the sheet
   and over Now Playing's parts, which come and go with the sheet. */
/* home's menu and panel come first; the title comes after the lists: a
   section's title grows out of home's menu across the rows coming in, and
   a list softens its cut edge by fading what is under it */
/* ND_STACK is a playlist's two covers, flying between their stack on the
   playlist's row and the rows of its first two tracks */
/* ND_VIEW is a screen of its own in place of the browser: Time & Date,
   Storage, Equalizer, Track Info, Legal Notices */
enum { V_NONE, V_CLOCK, V_STORAGE, V_EQ, V_INFO, V_KB, V_LEGAL };
static int view;
/* the order of the kinds is the order they are drawn in, bottom to top */
enum nkind { ND_HOME, ND_HPANEL, ND_HDR, ND_LIST, ND_TITLE, ND_STACK, ND_BART, ND_VIEW,
             ND_SHEET, ND_NPMETA, ND_NPPROG, ND_NPCHIPS, ND_ART, ND_QUEUE, ND_QS, ND_SB,
             ND_KINDS };
static const char *kind_name(int k)
{
    static const char *const names[ND_KINDS] = {
        "home", "home-panel", "header", "list", "title", "stack", "cover-under", "view",
        "sheet",
        "np-meta", "np-progress", "np-chips", "cover", "queue", "quick", "statusbar",
    };
    return k >= 0 && k < ND_KINDS ? names[k] : "-";
}
#define NID(k, i)   ((k) << 4 | (i))
#define NKIND(id)   ((id) >> 4)
#define HDR_COUNT   15      /* NID(ND_HDR, HDR_COUNT): Add Tracks' count */

struct node {
    unsigned char id;
    bool rel;                           /* y measured from the NP sheet */
    union {
        /* x y: the top left; home: the selected label on home */
        struct { int d, x, y; bool home; } title;
        struct { int d, x, y; } hdr;
        struct { int col, act; struct slotpos s; } list;
        /* cover, queue; seek -1: the playing track's, -2: the resume
           track's; ukey: an episode's show, whose cover stands in for its
           own; dim 0..256 takes from its alpha */
        struct { int x, y, w, h; uint32_t key, ukey; int32_t seek; int dim; bool panel; } rect;
        struct { int relx, rely, view; } band;  /* NP parts, quick screen, a view */
        /* a playlist's cover; lines: its edge and shade, 0..256 */
        struct { int x, y, lines; uint32_t key, ukey; const char *file; } stack;
        struct { int py; } sheet;
        struct { int w; } sb;
    };
};
#define SCENE_MAX   16
static struct node sc_a[SCENE_MAX], sc_b[SCENE_MAX];
static int n_a, n_b;
static int cur_py;                      /* the sheet's top edge, this frame */

enum tk { TK_NONE, TK_IN, TK_OUT, TK_NP_OPEN, TK_NP_CLOSE, TK_PLAY,
          TK_QUEUE_OPEN, TK_QUEUE_CLOSE, TK_QS_OPEN, TK_QS_CLOSE,
          TK_UNPLAY, TK_HOME_OPEN, TK_HOME_BACK, TK_VIEW_OPEN, TK_VIEW_CLOSE,
          TK_ADDT_OPEN, TK_ADDT_CLOSE };
static const short tk_total[] = { 0, 400, 400, 300, 230, 360, 260, 260,
                                  200, 200, 360, 400, 400, 260, 260,
                                  300, 300 };
static int tkind;

/* Add Tracks replaces the playlist wholesale: nothing on the two sides
   names the same thing, so nothing pairs; the status bar alone stays */
static bool tk_unpaired(int id)
{
    return (tkind == TK_ADDT_OPEN || tkind == TK_ADDT_CLOSE)
           && NKIND(id) != ND_SB;
}
static unsigned long tk_t0;
/* the view last opened is a page that pushes the screen out, not a panel
   over it: Track Info's; its close plays the same way */
static bool view_push;
static bool tk_on;
static bool art_rides;      /* the cover leaves with the sheet, not alone */
/* the flight's browser end is the selected row's thumbnail, not a cover
   of the level's own: on while the flight lasts */
static bool art_fly;

enum fxrole { FX_PAIR, FX_IN, FX_OUT };
/* off: the missing end of a one-sided node is synthesized from its own
   rect, projected just past the right edge, instead of a preset constant */
struct fx { short delay, dur, dx, dy; unsigned char fade, stagger, off; };

static bool np_quick;
static int np_chip;
#define NCHIPS 3
static const struct settings_list *chip_set[2];     /* shuffle, repeat */

/* a launch a press asked for, run by the covers' thread while Now
   Playing opens over the list (launch_job): stopping what plays waits
   its fade out, 0.4 s, and making the queue writes the disk, behind its
   wake when it is down: 0.5 to 1.1 s of a press with nothing moving,
   measured on device, were it run in the press. Run once the opening
   was over, as it was first, the opening's 430-460 ms came before the
   first sound. */
enum { LA_NONE, LA_LIST, LA_PLFILE, LA_BOOK };
/* the launch's phase; kind stays the job's data. The loop owns ASKED
   and IDLE; the covers' thread owns SENT -> BUSY -> RAN or FAILED, and
   hands back to ASKED when a database commit is under way. Same
   cross-thread contract as the flags it replaces: single-word writes,
   one owner per transition. */
enum { LP_IDLE, LP_ASKED, LP_SENT, LP_BUSY, LP_RAN, LP_FAILED };
static struct {
    int kind;
    const struct column *c; /* LA_LIST, LA_BOOK: its tracks are the queue */
    bool one;               /* its first file alone: a book of one file */
    int idx;                /* the queue's track to start */
    long el, off;           /* from el ms and byte off; 0, 0: where the
                               core resumes it */
    long ran;               /* the tick it ran at; 0: still to run */
    int phase;              /* LP_*: where it is */
    bool seen;              /* the loop noticed it finished */
} launch;

/* its track, which Now Playing shows from the press on: the queue is not
   made yet and the one it replaces still plays, then the core has no
   tags until it has read the file. Until the playing track is that one. */
static struct mp3entry pend_id3;
static uint32_t pend_key, pend_show;
static bool pend_on;

static struct mp3entry *playing_id3(void);
static struct mp3entry *shown_id3(void)
{
    return pend_on ? &pend_id3 : playing_id3();
}

/* the quick screen, a band over everything, in two pages: Light, Sleep
   and, while there is playback, Audio Effects; then those, two by two:
   the Equalizer, Bass Depth, Ear Fatigue Reduction and Volume Leveling */
#define QS_H        64
#define QS_FX_H     112
#define QS_CELL_H   48
static bool qs_open;
static int qs_page;
static int qs_sel;          /* the cell in focus, in reading order */
static int qs_h(void) { return qs_page ? QS_FX_H : QS_H; }
static int sleep_idx;
static const short sleep_min[] = { 0, 15, 30, 45, 60, 90, 120 };
static struct envelope vol_env = { 0, 0, T_VOL_SHOW, T_VOL_FADE };
static bool vol_shown;

/* lookup: the wheel, or a held PREV / NEXT, moves a target position */
static bool seek_on;
static int seek_hold;       /* -1 / 1 while PREV / NEXT is held */
static unsigned long seek_wind_t0, seek_wind_at;   /* held since, last moved */
static long seek_ms;
static unsigned long seek_t0;

/* lookup dropped: playback never moved */
static void seek_cancel(void)
{
    seek_on = false;
    seek_hold = 0;
}

/* the queue, over Now Playing */
static struct column qcol;
static struct arena qarena;
static int q_first, q_amount;
static bool q_open;

static void go(int kind, const char *what)
{
    tkind = kind;
    tk_t0 = NOW_US();
    tk_on = true;
    if (kind == TK_VIEW_OPEN)
        view_push = view == V_INFO;
    session_end();
    session_mark(what);
}

static struct node *nd(struct node *out, int *n, int id, bool rel)
{
    struct node *p = &out[(*n)++];
    rb->memset(p, 0, sizeof(*p));
    p->id = id;
    p->rel = rel;
    return p;
}

static int slot_top(const struct slotpos *s, int above, int f, int ha, int hb, int ga);

/* where row k of the active list has its thumbnail, as the list is now */
static bool row_thumb(int k, int *x, int *y)
{
    const struct column *c = &cols[depth];
    struct slotpos s = slot(depth, depth);
    int a = clampi(c->pos >> 8, 0, c->count - 1), f = c->pos & 255;
    int ha = row_h(c, a), hb = a + 1 < c->count ? row_h(c, a + 1) : ha;
    int above = 0;
    for (int i = 0; i < a; i++)
        above += row_h(c, i);
    int top = slot_top(&s, above, f, ha, hb, pq_gap(c, a));
    for (int i = a; i < k; i++)
        top += row_h(c, i);
    for (int i = k; i < a; i++)
        top -= row_h(c, i);
    int h = row_h(c, k);
    *x = s.x + TEXT_INSET + SEL_INDENT * row_open(c, k) / 256;
    *y = top + (h - pq_gap(c, k) - THUMB_S
                - (c->kind == K_PLAYLISTS || ip_row(c, k) ? STACK_DH : 0)) / 2;
    return *y > s.top - THUMB_S && *y < LCD_HEIGHT;
}

/* the cover of row k, when the row draws a plain thumbnail: a stack
   flies as a stack (ND_STACK), and New Playlist's plus is no cover */
static bool row_cover_of(const struct column *c, int k, uint32_t *key, uint32_t *ukey)
{
    const struct item *it = &c->items[k];
    if (!thumbs_in(c) || !it->file || c->kind == K_PLAYLISTS
        || rc_prev(c, k) || ip_row(c, k) || (c == lift.c && psel.moving && k == c->sel))
        return false;
    *key = it->key;
    *ukey = 0;
    if (c->kind == K_EPISODES || (c->kind == K_QUEUE && is_episode(it->file)))
    {
        *key = ep_key(it->file);
        *ukey = it->key;
    }
    return true;
}

/* the cover Now Playing shows: the track being launched, the one
   playing, or the one a resume would take up */
static void np_cover(uint32_t *key, uint32_t *ukey, int32_t *seek)
{
    struct mp3entry *id3 = playing_id3();
    *key = 0;
    *ukey = 0;
    /* launching, resuming: the track is not loaded yet, its cover is
       known */
    if (pend_on)
    {
        *key = pend_key;
        *ukey = pend_show;
    }
    else if (id3)
        track_cover(id3, key, ukey);
    else if (resume_ok)
    {
        *key = resume_key;
        *ukey = resume_show;
    }
    *seek = pend_on ? -5 : id3 ? -1 : -2;
}

/* a level with a cover of its own flies that one; everywhere else the
   thumbnail of the selected row stands in for it, as long as it is the
   very same cover: a playlist's track, a genre's, a flat episode */
static bool art_fly_ok(void)
{
    const struct column *c = &cols[depth];
    uint32_t key, ukey, nkey, nukey;
    int32_t seek;
    int x, y;
    if (home_on || view || art_at(depth) || !c->count)
        return false;
    np_cover(&nkey, &nukey, &seek);
    return nkey && row_cover_of(c, c->sel, &key, &ukey) && key == nkey && ukey == nukey
           && row_thumb(c->sel, &x, &y);
}

/* a stack's cover: an episode's is keyed by its file, on its show's */
static void stack_cover(struct node *p, bool ep, uint32_t key, const char *file)
{
    p->stack.key = ep ? ep_key(file) : key;
    p->stack.ukey = ep ? key : 0;
    p->stack.file = file;
}

/* the selected playlist's stack, or the covers of a playlist's first two
   rows: the back one first. In Progress's the same, with its list */
static void stack_nodes(struct node *out, int *n)
{
    const struct column *c = &cols[depth];
    int x, y;
    bool ip = ip_row(c, c->sel);
    if ((c->kind == K_PLAYLISTS || ip) && c->count && c->items[c->sel].file
        && row_thumb(c->sel, &x, &y))
    {
        const struct item *it = &c->items[c->sel];
        struct node *p;
        if (it->file2)
        {
            p = nd(out, n, NID(ND_STACK, 1), false);
            p->stack.x = x + STACK_BX;
            p->stack.y = y + STACK_BY;
            p->stack.lines = 256;
            stack_cover(p, ip, it->key2, it->file2);
        }
        p = nd(out, n, NID(ND_STACK, 0), false);
        p->stack.x = x;
        p->stack.y = y;
        p->stack.lines = 256;
        stack_cover(p, ip, it->key, it->file);
    }
    else if (c->kind == K_PLTRACKS || ip_list(c))
    {
        for (int k = MIN(c->count, 2) - 1; k >= 0; k--)
        {
            if (!row_thumb(k, &x, &y))
                continue;
            struct node *p = nd(out, n, NID(ND_STACK, k), false);
            p->stack.x = x;
            p->stack.y = y;
            stack_cover(p, ip_list(c), c->items[k].key, c->items[k].file);
        }
    }
}

/* the current state, as nodes, in drawing order */
static int scene_build(struct node *out)
{
    int n = 0;
    struct node *p;
    bool playing = tk_on && (tkind == TK_PLAY || tkind == TK_UNPLAY);

    /* the keyboard is a screen over anything, Now Playing too; so is a
       track's info opened from Up next */
    if (view == V_KB || (view == V_INFO && np_open))
    {
        /* keyed by the view: a view replacing another (the quick
           screen's Equalizer over Track Info) must not pair with it */
        nd(out, &n, NID(ND_VIEW, view), false)->band.view = view;
        /* the quick screen opens over Track Info as anywhere else */
        if (view == V_INFO && qs_open)
        {
            p = nd(out, &n, NID(ND_QS, 0), false);
            p->band.rely = LCD_HEIGHT - qs_h();
        }
        nd(out, &n, NID(ND_SB, 0), false)->sb.w = LCD_WIDTH;
        return n;
    }
    /* the browser is not part of Now Playing: under the sheet it is
       covered anyway, and starting playback sends it off to the left */
    if (!np_open && home_on)
    {
        p = nd(out, &n, NID(ND_HOME, 0), false);
        p = nd(out, &n, NID(ND_HPANEL, 0), false);
        p = nd(out, &n, NID(ND_TITLE, 0), false);
        p->title.home = true;
        home_label_at(hcol.sel, &p->title.x, &p->title.y);
    }
    else if (!np_open && view)
        nd(out, &n, NID(ND_VIEW, view), false)->band.view = view;
    else if (!np_open)
    {
        p = nd(out, &n, NID(ND_TITLE, 0), false);
        p->title.d = depth;
        p->title.x = title_x(depth);
        p->title.y = TITLE_Y;

        /* the picker's exit menu draws the header of the level under it,
           the one node both scenes share: it stays put as the menu opens */
        int hd = at_exit(depth) ? depth - 1 : depth;
        p = nd(out, &n, NID(ND_HDR, hd), false);
        p->hdr.d = hd;
        p->hdr.x = HOME_X;
        p->hdr.y = hdr_top(hd);
        if (hdrs[hd].apart)
        {
            /* one node on every level: it stays, or moves up and down */
            p = nd(out, &n, NID(ND_HDR, HDR_COUNT), false);
            p->hdr.d = hd;
            p->hdr.x = HOME_X;
            p->hdr.y = count_y(hd);
        }

        for (int i = 0; i <= depth; i++)
        {
            p = nd(out, &n, NID(ND_LIST, i), false);
            p->list.col = i;
            p->list.act = i == depth ? 256 : 0;
            p->list.s = slot(i, depth);
        }
        stack_nodes(out, &n);
    }
    if (np_open && !playing)
    {
        p = nd(out, &n, NID(ND_SHEET, 0), false);
        p->sheet.py = SB_H;
    }
    if (np_open)
    {
        /* on the way out the cover keeps its own id and stops following the
           sheet: unpaired and still, it fades where it sits instead of
           flying to the browser's slot above a sheet that hides everything */
        p = nd(out, &n, NID(ND_ART, art_rides ? 1 : 0), !art_rides);
        p->rect.x = 16; p->rect.y = 8; p->rect.w = 112; p->rect.h = 112;
        np_cover(&p->rect.key, &p->rect.ukey, &p->rect.seek);
    }
    else if (home_on)
    {
        /* Now Playing's panel holds the cover, which flies into the sheet
           when it opens; it slides and fades with the menu's position */
        if (hcol.count && home_ent[0] == H_NP && hcol.pos < 256)
        {
            p = nd(out, &n, NID(art_rides ? ND_BART : ND_ART, 0), false);
            int side = HOME_ART_FILL ? LCD_HEIGHT : ART_S;
            p->rect.x = HOME_ART_FILL ? HPANEL_X + (LCD_WIDTH - HPANEL_X - side) / 2 : HART_X;
            p->rect.y = (HOME_ART_FILL ? 0 : HART_Y) - HP_SLIDE * hcol.pos / 256;
            p->rect.w = p->rect.h = side;
            p->rect.dim = hcol.pos;
            p->rect.panel = true;
            struct mp3entry *id3 = playing_id3();
            if (id3)
                track_cover(id3, &p->rect.key, &p->rect.ukey);
            else
            {
                p->rect.key = resume_key;
                p->rect.ukey = resume_show;
            }
            p->rect.seek = id3 ? -1 : -2;
        }
    }
    else if (!view && art_at(depth))
    {
        p = nd(out, &n, NID(art_rides ? ND_BART : ND_ART, 0), false);
        art_rect(depth, &p->rect.x, &p->rect.y, &p->rect.w, &p->rect.h);
        art_of_level(depth, &p->rect.key, &p->rect.seek, &p->rect.ukey);
    }
    else if (!view && art_fly)
    {
        /* no cover on this level: the selected row's thumbnail is the
           other end of Now Playing's flight */
        int x, y;
        if (row_thumb(cols[depth].sel, &x, &y))
        {
            p = nd(out, &n, NID(ND_ART, 0), false);
            p->rect.x = x;
            p->rect.y = y;
            p->rect.w = p->rect.h = THUMB_S;
            np_cover(&p->rect.key, &p->rect.ukey, &p->rect.seek);
        }
    }
    if (np_open)
    {
        static const short rely[3] = { 8, 132, 172 };
        for (int i = 0; i < 3; i++)
        {
            p = nd(out, &n, NID(ND_NPMETA + i, 0), true);
            p->band.rely = rely[i];
        }
    }
    if (q_open)
    {
        p = nd(out, &n, NID(ND_QUEUE, 0), true);
        p->rect.x = 0;
    }
    if (qs_open)
    {
        p = nd(out, &n, NID(ND_QS, 0), false);
        p->band.rely = LCD_HEIGHT - qs_h();
    }
    p = nd(out, &n, NID(ND_SB, 0), false);
    p->sb.w = np_open || view ? LCD_WIDTH : home_on ? HPANEL_X : sb_width(depth);
    return n;
}

/* how a node that is only in one of the two scenes gets there */
static struct fx fx_for(int id, int role, int kind)
{
    struct fx f = { 0, tk_total[kind], 0, 0, 0, 0, 0 };
    int k = NKIND(id);
    /* a node that lives on one side only fades by default: anything a
       preset forgets would otherwise sit opaque and vanish at the end */
    f.fade = role != FX_PAIR;
    switch (kind)
    {
        case TK_IN:
        case TK_OUT:
            f.dur = T_LEVEL;
            if (k == ND_LIST)
            {
                if (role != FX_PAIR)
                {
                    /* a column stays put and plays its rows one by one,
                       in on the way down, out on the way back up; a slide
                       of the whole block would hide the staircase */
                    if (role == FX_OUT)
                        f.stagger = 10; /* leavers go early and together:
                                           all gone by ~240 ms, before the
                                           returning column has settled */
                    else
                    {
                        f.stagger = 20;
                        f.delay = 60;   /* let the fading column clear the
                                           ground before rows land on it */
                    }
                }
                else if (kind == TK_OUT && (id & 15) < depth)
                {
                    f.delay = 50;           /* the left column leaves last */
                    f.dur = 210;
                }
            }
            else if (k == ND_HDR && role != FX_PAIR)
            {
                /* the header leaves sideways and its replacement comes
                   in from the other side, a little later; in Add Tracks
                   once the count has risen above it */
                bool leaving = role == FX_OUT;
                f.fade = 1;
                f.dx = (kind == TK_IN) == leaving ? -48 : 48;
                f.delay = leaving ? 0 : addt.on && kind == TK_IN ? 160 : 90;
                f.dur = leaving ? 130 : 170;
            }
            else if (k == ND_HDR && (id & 15) == HDR_COUNT)
            {
                /* Add Tracks' count rises first on the way down, once
                   the title has slid off its way, and comes back once
                   the name under it has gone */
                f.delay = kind == TK_IN ? 60 : 110;
                f.dur = 150;
            }
            else if (k == ND_TITLE && kind == TK_OUT && addt.on && depth == 1
                     && addt_deep(2))
                f.delay = 130;      /* back over the count once it is down */
            else if (k == ND_STACK)
            {
                /* the second cover leaves the stack, or reaches it, a
                   row's stagger after the first */
                f.dur = 320;
                f.delay = (id & 15) ? 40 : 0;
            }
            else if (k == ND_ART && role != FX_PAIR)
            {
                /* the cover rides the same lateral flow as the rows: in
                   from past the right edge, out through it, no fade pop */
                f.off = 1;
                f.fade = 0;
                f.dur = 300;
                f.delay = kind == TK_IN ? 100 : 0;
            }
            break;
        case TK_ADDT_OPEN:
        case TK_ADDT_CLOSE:
        {
            /* the picker comes in whole from the right over the playlist,
               which slips a step left, and leaves the way it came; its
               rows and header keep a level's staircase */
            bool picker = (kind == TK_ADDT_OPEN) != (role == FX_OUT);
            f.dur = T_LEVEL;
            f.fade = 1;
            if (!picker)
            {
                f.dx = -32;
                if (role == FX_IN)
                    f.delay = 40;
                break;
            }
            f.dx = 96;
            if (k == ND_LIST)
            {
                if (role == FX_IN)
                {
                    f.stagger = 20;
                    f.delay = 60;
                }
                else
                    f.stagger = 10;
            }
            else if (k == ND_HDR)
            {
                f.dx = 48;
                f.delay = role == FX_IN ? 90 : 0;
                f.dur = role == FX_IN ? 170 : 130;
            }
            break;
        }
        case TK_VIEW_OPEN:
        case TK_VIEW_CLOSE:
            /* a view over a list: the view slides in from the right and
               back out, the list only fades, left as it was seen */
            if (role == FX_PAIR)
                break;
            /* over Now Playing, and Track Info anywhere, a page more: the
               view pushes the screen out to the left, edge to edge, and
               back. Nothing fades: Up next lies over the cover, which
               would show through */
            if (np_open || view_push)
            {
                f.fade = 0;
                f.dur = T_LEVEL;
                /* the view in the foreground (opening, or leaving as it
                   closes) passes through the right edge; everything else,
                   a replaced view included, pushes out to the left */
                bool fore = (role == FX_IN) == (kind == TK_VIEW_OPEN);
                f.dx = k == ND_VIEW && fore ? LCD_WIDTH : -LCD_WIDTH;
                if (k == ND_QS)
                {
                    /* the quick screen only knows its height: it cannot
                       ride the push, it leaves the way it always does */
                    f.dx = 0;
                    f.dy = qs_h() + 8;
                    f.fade = 1;
                }
                break;
            }
            if (k == ND_VIEW)
            {
                f.dx = 48;
                f.delay = kind == TK_VIEW_OPEN ? 60 : 0;
                f.dur = kind == TK_VIEW_OPEN ? 200 : 140;
            }
            else
            {
                f.delay = kind == TK_VIEW_OPEN ? 0 : 60;
                f.dur = kind == TK_VIEW_OPEN ? 120 : 200;
            }
            break;
        case TK_NP_OPEN:
            f.dur = T_NP_STAGE;
            if (k == ND_SHEET)
                f.dy = LCD_HEIGHT - SB_H;
            else if (k == ND_ART)
            {
                if (role == FX_PAIR)
                    f.dur = T_LEVEL;        /* the cover flies to its place */
                else { f.dy = 48; f.fade = 1; }
            }
            else if (k == ND_NPMETA || k == ND_NPPROG || k == ND_NPCHIPS)
            {
                f.delay = k == ND_NPMETA ? 40 : k == ND_NPPROG ? 60 : 80;
                f.dy = 48;
                f.fade = 1;
            }
            break;
        case TK_NP_CLOSE:
            f.dur = T_NP_CLOSE;
            if (k == ND_SHEET)
                f.dy = LCD_HEIGHT - SB_H;
            else if (k == ND_QUEUE)
                f.dx = LCD_WIDTH;
            else if (k == ND_QS)
                f.dy = qs_h() + 8;
            break;
        case TK_QS_OPEN:
        case TK_QS_CLOSE:
            f.dur = T_NP_STAGE;
            if (k == ND_QS)
            {
                f.dy = qs_h() + 8;
                f.fade = 1;
            }
            break;
        case TK_QUEUE_OPEN:
        case TK_QUEUE_CLOSE:
            f.dur = T_QUEUE;
            if (k == ND_QUEUE)
                f.dx = LCD_WIDTH;
            break;
        case TK_PLAY:
            /* the browser leaves to the left, the cover flies into place
               and Now Playing gathers around it */
            f.dur = T_NP_STAGE;
            if (k == ND_HDR)
            {
                f.dur = 130;
                f.dx = -48;
                f.fade = 1;
            }
            else if (k == ND_LIST)
            {
                f.dur = 240;
                f.dx = -LCD_WIDTH;
            }
            else if (k == ND_ART)
            {
                if (role == FX_PAIR)
                    f.dur = T_NP_OPEN;
                else { f.dy = 48; f.fade = 1; }
            }
            else if (k == ND_NPMETA)
            {
                f.delay = 60; f.dur = 220; f.dx = 64; f.fade = 1;
            }
            else if (k == ND_NPPROG)
            {
                f.delay = 120; f.dur = 200; f.dy = 48; f.fade = 1;
            }
            else if (k == ND_NPCHIPS)
            {
                f.delay = 160; f.dur = 200; f.dy = 48; f.fade = 1;
            }
            break;
        case TK_UNPLAY:
            /* the opening flight backwards: Now Playing scatters the way
               it gathered, the cover flies home over a browser that comes
               back from the left; no sheet anywhere */
            f.dur = T_NP_STAGE;
            if (k == ND_HDR)
            {
                f.delay = 90; f.dur = 170; f.dx = -48;
            }
            else if (k == ND_LIST)
            {
                f.delay = 40; f.dur = 260; f.dx = -LCD_WIDTH;
            }
            else if (k == ND_ART && role == FX_PAIR)
                f.dur = T_NP_OPEN;
            else if (k == ND_ART)
                f.dy = 48;
            else if (k == ND_NPMETA)
            {
                f.delay = 40; f.dur = 200; f.dx = 64;
            }
            else if (k == ND_NPPROG)
            {
                f.delay = 20; f.dur = 180; f.dy = 48;
            }
            else if (k == ND_NPCHIPS)
            {
                f.dur = 160; f.dy = 48;
            }
            break;
        case TK_HOME_OPEN:
        case TK_HOME_BACK:
        {
            /* the selected label grows into the section's title while the
               other entries leave to the left one by one and the panel
               moves off to the right; the section's rows come in after.
               Coming back plays it the other way round. */
            bool open = kind == TK_HOME_OPEN;
            f.dur = T_LEVEL;
            if (k == ND_TITLE)
                f.dur = T_MORPH;
            else if (k == ND_HOME)
            {
                f.stagger = HOME_STAGGER;
                f.fade = 0;     /* each row fades on its own step */
                f.delay = open ? 0 : 60;
            }
            else if (k == ND_HPANEL)
            {
                f.dx = 48;
                f.dur = 200;
                f.delay = open ? 0 : 100;
            }
            else if (k == ND_LIST && role != FX_PAIR)
            {
                f.stagger = HOME_STAGGER;
                f.fade = 0;
                f.delay = open ? 60 : 0;
            }
            else if (k == ND_HDR && role != FX_PAIR)
            {
                f.dx = 48;
                f.delay = open ? 120 : 0;
                f.dur = open ? 170 : 130;
            }
            break;
        }
        default:
            break;
    }
    if (f.dur <= 0)
        f.dur = 1;
    return f;
}

/* where a one-sided node comes from, or goes to */
static void node_delta(struct node *n, const struct fx *f)
{
    switch (NKIND(n->id))
    {
        case ND_HDR:
            n->hdr.x += f->dx;
            n->hdr.y += f->dy;
            break;
        case ND_LIST:
            n->list.s.x += f->dx;
            break;
        case ND_TITLE:
            n->title.x += f->dx;
            break;
        case ND_STACK:
            n->stack.x += f->dx;
            break;
        case ND_SHEET:
            n->sheet.py += f->dy;
            break;
        case ND_BART:
        case ND_ART:
        case ND_QUEUE:
            if (f->off)
                n->rect.x = LCD_WIDTH;
            n->rect.x += f->dx;
            n->rect.y += f->dy;
            break;
        case ND_NPMETA:
        case ND_NPPROG:
        case ND_NPCHIPS:
        case ND_QS:
        case ND_HOME:
        case ND_HPANEL:
        case ND_VIEW:
            n->band.relx += f->dx;
            n->band.rely += f->dy;
            break;
        case ND_SB:
            n->sb.w += f->dx;
            break;
        default:
            break;
    }
}

static int scene_find(const struct node *s, int n, int id)
{
    for (int i = 0; i < n; i++)
        if (s[i].id == id)
            return i;
    return -1;
}

/* where a node's geometry stands, p of the way from one scene to the next */
static void node_blend(const struct node *fr, struct node *to, int p)
{
    switch (NKIND(to->id))
    {
        case ND_HDR:
            to->hdr.x = lerp(fr->hdr.x, to->hdr.x, p);
            to->hdr.y = lerp(fr->hdr.y, to->hdr.y, p);
            break;
        case ND_LIST:
            to->list.act = lerp(fr->list.act, to->list.act, p);
            to->list.s.x = lerp(fr->list.s.x, to->list.s.x, p);
            to->list.s.w = lerp(fr->list.s.w, to->list.s.w, p);
            to->list.s.top = lerp(fr->list.s.top, to->list.s.top, p);
            to->list.s.focus = lerp(fr->list.s.focus, to->list.s.focus, p);
            to->list.s.anchor = lerp(fr->list.s.anchor, to->list.s.anchor, p);
            to->list.s.fol = lerp(fr->list.s.fol, to->list.s.fol, p);
            to->list.s.pas = lerp(fr->list.s.pas, to->list.s.pas, p);
            break;
        case ND_BART:
        case ND_ART:
        case ND_QUEUE:
            to->rect.x = lerp(fr->rect.x, to->rect.x, p);
            to->rect.y = lerp(fr->rect.y, to->rect.y, p);
            to->rect.w = lerp(fr->rect.w, to->rect.w, p);
            to->rect.h = lerp(fr->rect.h, to->rect.h, p);
            to->rect.dim = lerp(fr->rect.dim, to->rect.dim, p);
            break;
        case ND_NPMETA:
        case ND_NPPROG:
        case ND_NPCHIPS:
        case ND_QS:
        case ND_HOME:
        case ND_HPANEL:
            to->band.relx = lerp(fr->band.relx, to->band.relx, p);
            to->band.rely = lerp(fr->band.rely, to->band.rely, p);
            break;
        case ND_SHEET:
            to->sheet.py = lerp(fr->sheet.py, to->sheet.py, p);
            break;
        case ND_SB:
            to->sb.w = lerp(fr->sb.w, to->sb.w, p);
            break;
        case ND_STACK:
            to->stack.x = lerp(fr->stack.x, to->stack.x, p);
            to->stack.y = lerp(fr->stack.y, to->stack.y, p);
            to->stack.lines = lerp(fr->stack.lines, to->stack.lines, p);
            break;
        case ND_TITLE:
            /* its text and its end, home or a section, stay discrete */
            to->title.x = lerp(fr->title.x, to->title.x, p);
            to->title.y = lerp(fr->title.y, to->title.y, p);
            break;
        default:
            break;
    }
}

/* the origin of a new transition is what is on screen right now: with one
   still running, every node is captured mid-flight; snapping it to its
   resting place would jump the frame and restart clocks that the eye has
   already integrated */
static bool cap_held;       /* the scene on screen is already captured */

static void scene_capture(void)
{
    static struct node tmp[SCENE_MAX];
    if (cap_held)
        return;
    int nt = scene_build(tmp);
    if (tk_on)
    {
        int ms = (int)((NOW_US() - tk_t0) / 1000);
        for (int i = 0; i < nt; i++)
        {
            int j = scene_find(sc_b, n_b, tmp[i].id);
            if (j < 0)
                continue;       /* not on screen yet: as built */
            int k = tk_unpaired(tmp[i].id) ? -1 : scene_find(sc_a, n_a, tmp[i].id);
            struct fx f = fx_for(tmp[i].id, k >= 0 ? FX_PAIR : FX_IN, tkind);
            int p = ease(clampi((ms - f.delay) * 256 / f.dur, 0, 256));
            struct node from = k >= 0 ? sc_a[k] : sc_b[j];
            if (k < 0)
                node_delta(&from, &f);
            node_blend(&from, &tmp[i], p);
        }
    }
    rb->memcpy(sc_a, tmp, nt * sizeof(tmp[0]));
    n_a = nt;
}

static int vol_vis(void)
{
    int in, vis;
    if (!vol_shown)
        return 0;
    env_at(&vol_env, now_us, &in, &vis);
    return vis;
}

/* ---------- the queue ---------- */
/* queue rows are named a block around the first that shows at a time: their
   files from the playlist, then one pass over the database for title,
   artist and cover, as a playlist's tracks are. A full arena lets the names
   made so far go; they are made again as they show, unless a row is lifted
   and the rows are not in the playlist's order. */
#define Q_BLOCK     32
#define Q_ROW_STR   (MAX_PATH + 256)    /* a row's file, title and artist, at most */
static void queue_fill(struct column *c, int k)
{
    struct arena *a = c->ar;
    if (a->size - a->items_used - a->str_used < Q_BLOCK * Q_ROW_STR && lift.c != c)
    {
        for (int i = 0; i < c->count; i++)
        {
            struct item *it = &c->items[i];
            it->name = it->sub = it->file = NULL;
            it->fit_w = it->sfit_w = 0;
        }
        a->str_used = 0;
    }
    int b0 = MAX(k - Q_BLOCK / 2, 0), b1 = MIN(b0 + Q_BLOCK, c->count), n = 0;
    for (int i = b0; i < b1; i++)
    {
        struct item *it = &c->items[i];
        struct playlist_track_info info;
        if (it->name)
            continue;
        it->name = "?";
        if (rb->playlist_get_track_info(NULL, (q_first + i) % q_amount, &info) < 0
            || !(it->file = arena_str(a, info.filename)))
            continue;
        it->name = pl_pretty(a, it->file);
        it->key = is_episode(it->file) ? 0 : dir_key(it->file);    /* a show's: from the database */
        /* the playlist's paths may name their volume, the database's not */
        pl_hs[n++] = (struct plhash){ path_hash(db_rel(it->file)), i };
    }
    db_col = c;
    db_pass(n, pltrack_path, pltrack_hit);
}

/* a book's chapters stand in for the queue while one plays: the rows are
   bcol's own */
static bool q_book;

/* the queue's column read again, its selection on row sel (-1: the
   track playing). False when there is nothing to list. */
static bool queue_load(int sel)
{
    struct column *c = &qcol;
    int ch = book_live_at(&bcol, playing_id3());
    q_book = ch >= 0 && bcol.count > 1;
    q_amount = rb->playlist_amount();
    if (q_amount <= 0 && !q_book)
        return false;
    rb->memset(c, 0, sizeof(*c));
    c->two = true;
    if (q_book)
    {
        c->kind = K_CHAPTERS;
        c->ar = &barena;
        c->items = bcol.items;
        c->count = bcol.count;
        c->sel = ch;
    }
    else
    {
        c->kind = K_QUEUE;
        c->ar = &qarena;
        qarena.items_used = qarena.str_used = 0;
        int n = MIN(q_amount, (int)(qarena.size / (sizeof(struct item) + 48)));
        c->items = arena_items(&qarena, n);
        rb->memset(c->items, 0, n * sizeof(struct item));
        c->count = n;
        q_first = rb->playlist_get_first_index(NULL);
        c->sel = clampi(sel >= 0 ? sel : rb->playlist_get_display_index() - 1, 0, n - 1);
    }
    c->pos = c->sel * 256;
    c->open_row = c->sel;
    tw_set(&c->open_tw, 256);
    c->close_row = -1;
    return true;
}

/* Up next's menu, a row lifted, a rating being set: all let go */
static void qm_reset(void)
{
    qm_open = rate_edit = false;
    if (lift.c == &qcol)
        lift.c = NULL;
    qm_p = 0;
}

static void queue_show(bool open)
{
    if (open && !queue_load(-1))
        return;
    qm_reset();
    scene_capture();
    q_open = open;
    if (open)
        seek_cancel();      /* the wheel is the rows' now */
    go(open ? TK_QUEUE_OPEN : TK_QUEUE_CLOSE, open ? "queue open" : "queue close");
}

static void book_start(int k, bool anim);

static void queue_play(void)
{
    if (q_book)
        book_start(qcol.sel, false);
    else
        rb->playlist_start((q_first + qcol.sel) % q_amount, 0, 0);
    queue_show(false);
}

/* ---------- drawing: lists ---------- */
static unsigned long info_free_kib, info_size_kib;   /* read as General opens */

/* kib in MB under a GB, then in GB, one decimal under 100 */
static void fmt_size(char *buf, size_t n, unsigned long kib)
{
    unsigned long t = (unsigned long)((unsigned long long)kib * 10 / (1024 * 1024));
    if (t < 10)
        rb->snprintf(buf, n, "%lu MB", (kib + 512) / 1024);
    else if (t < 1000)
        rb->snprintf(buf, n, "%lu.%lu GB", t / 10, t % 10);
    else
        rb->snprintf(buf, n, "%lu GB", (t + 5) / 10);
}

static void fmt_hm(char *buf, size_t n, int min)
{
    if (min < 60)
        rb->snprintf(buf, n, "%d min", min);
    else
        rb->snprintf(buf, n, "%d h %d min", min / 60, min % 60);
}

/* an About row's value, as of this frame */
static const char *info_value(int id, char *buf, size_t n)
{
    char a[16], b[16];
    switch (id)
    {
        case INFO_VERSION:
            rb->snprintf(buf, n, "Chantecler %s", rb->rbversion);
            return buf;
        case INFO_STORAGE:
            fmt_size(a, sizeof(a), info_free_kib);
            fmt_size(b, sizeof(b), info_size_kib);
            rb->snprintf(buf, n, "%s free of %s", a, b);
            return buf;
        default:    /* INFO_BATTERY */
        {
            int pct = rb->battery_level();
            if (pct < 0)
                return "Unknown";
            if (rb->charging_state())
                rb->snprintf(buf, n, "%d%% · Charging", pct);
            else
            {
                fmt_hm(a, sizeof(a), rb->battery_time());
                rb->snprintf(buf, n, "%d%% · %s left", pct, a);
            }
            return buf;
        }
    }
}

/* ---------- a row: what panel, menu and list rows share ---------- */
/* a row's colour: base, turned to the selection's ink as the box covers
   it (0..256), faded in by al */
static unsigned row_ink(unsigned base, int cover, int al)
{
    return mix(C_BG, mix(base, C_ONSEL, cover), al);
}

/* a row's label cut with "..." to maxw in fnt; measured once a width and
   weight, the cut kept in the item */
static const char *row_fit(struct item *it, int fnt, int maxw)
{
    int key = FIT_KEY(maxw * 2 + (fnt == F_LISTB));
    if (it->fit_w != key)
    {
        it->fit_w = key;
        it->fit_len = fit_len(it->name, fnt, maxw);
    }
    return fitted(it->name, it->fit_len);
}

static bool row_scrolls(const struct column *c);

/* a row's label as cut; the selected row's, cut and still (under the box
   whole, faded in whole), scrolls through instead */
static void row_text(const struct column *c, int k, const struct item *it,
                     const char *label, int x, int y, int maxw, int fnt, unsigned col,
                     bool still)
{
    if (!(still && it->fit_len >= 0 && k == c->sel && row_scrolls(c)
          && scr_text(SCR_ROW, (uintptr_t)it->name, x, y, maxw, it->name, fnt, col)))
        text(x, y, label, fnt, col);
}

/* a row is [lead] label (second line under it) ........ [trail]: the
   lead and the trail's pieces take their room, the label is cut to what
   is left. A piece is one of the shared ones or draws itself */
enum { RP_NONE, RP_SPACE, RP_TEXT, RP_SWITCH, RP_SLIDER, RP_CUSTOM };
struct row;
struct row_part {
    char kind;
    bool muted;             /* RP_TEXT: in the muted ink */
    short w, gap;           /* its room (RP_TEXT: measured), the gap left of it */
    int v;                  /* RP_SWITCH on, RP_SLIDER 0..256 */
    const char *s;          /* RP_TEXT; the second line's text */
    /* RP_CUSTOM: drawn in its room from x; y the row's top, or the second
       line's */
    void (*draw)(const struct row *r, const struct row_part *p, int x, int y);
    const void *arg;
};
#define ROW_TRAIL 2
struct row {
    const struct column *c;
    int k;
    struct item *it;
    int x0, xr, y, h;       /* the label's left at rest, the right end, the row */
    int cover, al;          /* under the box 0..256, faded in 0..256 */
    int fnt;                /* the label's */
    unsigned ink;           /* the label's, before the box turns it */
    bool two;               /* room for a second line */
    bool scrolls;           /* the selected label scrolls when cut */
    struct row_part lead;
    struct row_part sub;    /* RP_TEXT or RP_CUSTOM, under the label */
    bool sub_fit;           /* the second line's text is cut, kept in the item */
    bool sub_fresh;         /* made for this frame: measured anew */
    struct row_part trail[ROW_TRAIL];   /* from the right end */
    /* where the block (lead and label) of a width starts; NULL at x0 */
    int (*place)(const struct row *r, int w);
    const void *ctx;
    int ly;                 /* the label's top, w_row's */
    bool nolabel;           /* the label is on its way to the title */
};

static void row_part_draw(const struct row *r, const struct row_part *p, int x)
{
    switch (p->kind)
    {
    case RP_TEXT:
        text_right(x + p->w, r->ly, p->s, F_LIST,
                   row_ink(p->muted ? C_MUTED : C_FG, r->cover, r->al));
        break;
    case RP_SWITCH:
        draw_switch(x, r->y + (r->h - 14) / 2, p->v, r->cover > 128, r->al);
        break;
    case RP_SLIDER:
        w_slide(x, r->y + (r->h - 14) / 2, p->w, p->v, r->cover > 128, false, r->al);
        break;
    case RP_CUSTOM:
        p->draw(r, p, x, r->y);
        break;
    }
}

static void w_row(struct row *r)
{
    int tx[ROW_TRAIL], fx = r->xr;
    for (int i = 0; i < ROW_TRAIL && r->trail[i].kind != RP_NONE; i++)
    {
        struct row_part *p = &r->trail[i];
        if (p->kind == RP_TEXT)
            p->w = text_w(p->s, F_LIST);
        fx -= p->w;
        tx[i] = fx;
        fx -= p->gap;
    }
    int lw = r->lead.w, maxw = fx - r->x0 - lw;
    r->ly = r->two ? r->y + (r->h - lead(F_LIST) - font_h[F_ROW2]) / 2
                   : r->y + (r->h - font_h[F_LIST]) / 2;
    struct item *it = r->it;
    char lbuf[128];
    const char *label = row_fit(it, r->fnt, maxw);
    const char *sub = r->sub.kind == RP_TEXT ? r->sub.s : NULL;
    if (sub && r->sub_fit)
    {
        /* fitted() has one buffer, which the second line's takes next */
        if (label != it->name)
        {
            rb->strlcpy(lbuf, label, sizeof(lbuf));
            label = lbuf;
        }
        if (it->sfit_w != FIT_KEY(maxw) || r->sub_fresh)
        {
            it->sfit_w = FIT_KEY(maxw);
            it->sfit_len = fit_len(sub, F_ROW2, maxw);
        }
        sub = fitted(sub, it->sfit_len);
    }
    int bx = r->x0, sx = r->x0 + lw;
    if (r->place)
    {
        /* without a lead, each line is placed on its own */
        int tw = text_w(label, r->fnt), sw = sub ? text_w(sub, F_ROW2) : 0;
        bx = r->place(r, lw + (lw ? MAX(tw, sw) : tw));
        sx = lw ? bx + lw : sub ? r->place(r, sw) : bx;
    }
    unsigned fg = row_ink(r->ink, r->cover, r->al);
    if (r->nolabel)
        ;
    else if (r->scrolls)
        row_text(r->c, r->k, it, label, bx + lw, r->ly, maxw, r->fnt, fg,
                 r->cover == 256 && r->al == 256);
    else
        text(bx + lw, r->ly, label, r->fnt, fg);
    if (sub)
        text(sx, r->ly + lead(F_LIST), sub, F_ROW2, row_ink(C_MUTED, r->cover, r->al));
    else if (r->sub.kind == RP_CUSTOM)
        r->sub.draw(r, &r->sub, sx, r->ly + lead(F_LIST));
    for (int i = 0; i < ROW_TRAIL && r->trail[i].kind != RP_NONE; i++)
        row_part_draw(r, &r->trail[i], tx[i]);
    if (r->lead.kind == RP_CUSTOM)
        r->lead.draw(r, &r->lead, bx, r->y);
}

/* a colour setting's square: the accent's, ringed where it would sit on
   itself; a colorway's ground and accent, halves of one ringed square */
static void row_swatch(const struct row *r, const struct row_part *p, int x, int y)
{
    bool on = r->cover > 128;
    int al = r->al, sy = y + (r->h - 12) / 2;
    if (p->arg == &rb->global_settings->shell_accent)
    {
        fill(x, sy, 12, 12, mix(C_BG, on ? C_ONSEL : C_ACCENT, al));
        if (on)
            fill(x + 2, sy + 2, 8, 8, mix(C_BG, C_ACCENT, al));
    }
    else
    {
        fill(x, sy, 12, 12, mix(C_BG, on ? C_ONSEL : C_FG, al));
        fill(x + 1, sy + 1, 5, 10, C_BG);
        fill(x + 6, sy + 1, 5, 10, mix(C_BG, C_ACCENT, al));
    }
}

static const char *eq_name(void);
static void draw_panel_row(struct column *c, int k, int ox, int y, int w, int h,
                           int cover, int open, int al)
{
    const struct prow *p = &c->ps->rows[k];
    struct item *it = &c->ps->items[k];
    char buf[40];
    bool on = cover > 128;
    int lx = ox + TEXT_INSET + SEL_INDENT * open / 256;
    int xr = ox + w - 8;
    struct row r = {
        .c = c, .k = k, .it = it, .x0 = lx, .xr = xr, .y = y, .h = h,
        .cover = cover, .al = al, .fnt = on ? F_LISTB : F_LIST, .ink = C_FG,
        .two = row_tall(c, k), .sub_fit = true,
    };
    if (r.two)
        r.sub = (struct row_part){ .kind = RP_TEXT, .s = BIG_BATT_SUB };

    if (p->kind == P_HEADER)
    {
        int i = rb->strlcpy(buf, it->name, sizeof(buf));
        for (i = MIN(i, (int)sizeof(buf) - 1); i-- > 0;)
            if (buf[i] >= 'a' && buf[i] <= 'z')
                buf[i] -= 'a' - 'A';
        text(ox + TEXT_INSET, y + 8, buf, F_CAP, mix(C_BG, C_MUTED, al));
        return;
    }
    if (p->kind == P_ACTION)
    {
        /* Rebuild asks first; Update says how far its scan is */
        struct tagcache_stat *st = rb->tagcache_get_stat();
        const char *v = ">";
        if (p->off == ACT_UPDATE)
        {
            v = st->ready ? "" : "Not ready";
            if (st->updating)
            {
                rb->snprintf(buf, sizeof(buf), "%d files", st->processed_entries);
                v = buf;
            }
        }
        if (v[0])
            r.trail[0] = (struct row_part){ .kind = RP_TEXT, .gap = 8, .s = v,
                                            .muted = p->off == ACT_UPDATE };
        w_row(&r);
        return;
    }
    if (p->kind == P_INFO)
    {
        /* the value on the right; Storage opens a view of its own */
        struct row_part *t = r.trail;
        if (p->off == INFO_STORAGE)
            *t++ = (struct row_part){ .kind = RP_TEXT, .gap = 8, .s = ">" };
        *t = (struct row_part){ .kind = RP_TEXT, .muted = true, .gap = 8,
                                .s = info_value(p->off, buf, sizeof(buf)) };
        w_row(&r);
        return;
    }
    const struct settings_list *s = c->ps->set[k];
    bool slides = s && row_slides(p, s);
    const char *v = NULL;           /* the value, as the core words it */
    int count = 1, val = 0;
    if (s && !set_is(s, F_BOOL_SETTING))
    {
        v = rb->option_get_valuestring(s, buf, sizeof(buf), *(int *)s->setting);
        if (slides)
            rb->get_setting_info_for_bar(s, 0, &count, &val);
    }
    int fr = count > 1 ? val * 256 / (count - 1) : 0;
    if (k == c->sel && slides && edit_p > 128)
    {
        /* being set: the label small on top, the slider under it */
        unsigned fg = row_ink(C_FG, cover, al);
        text(lx, y + 3, it->name, F_CAP, fg);
        text_right(xr, y + 17, v, F_LIST, fg);
        w_slide(lx, y + 19, w - 72 - (lx - ox), fr, on, true, al);
        return;
    }
    /* the widget on the right, the value left of it */
    const struct user_settings *gs = rb->global_settings;
    struct row_part *t = r.trail;
    if (!s)
    {
        *t++ = (struct row_part){ .kind = RP_TEXT, .gap = 8, .s = ">" };
        /* the Equalizer's link says the preset it is on, Battery its level */
        if (p->kind == P_LINK && p->lang == LANG_EQUALIZER)
            *t = (struct row_part){ .kind = RP_TEXT, .muted = true, .gap = 8,
                                    .s = eq_name() };
        else if (p->kind == P_PANEL && p->off == PANEL_BATTERY)
            *t = (struct row_part){ .kind = RP_TEXT, .muted = true, .gap = 8,
                                    .s = info_value(INFO_BATTERY, buf, sizeof(buf)) };
    }
    else if (set_is(s, F_BOOL_SETTING))
        *t = (struct row_part){ .kind = RP_SWITCH, .w = 28, .gap = 8,
                                .v = *(bool *)s->setting };
    else if (slides)
    {
        *t++ = (struct row_part){ .kind = RP_SLIDER, .w = 72, .gap = 8, .v = fr };
        *t = (struct row_part){ .kind = RP_TEXT, .muted = true, .gap = 8, .s = v };
    }
    else
    {
        if (s->setting == &gs->shell_accent || s->setting == &gs->shell_affiche_cw
            || s->setting == &gs->shell_ludique_cw)
            *t++ = (struct row_part){ .kind = RP_CUSTOM, .w = 12, .gap = 6,
                                      .draw = row_swatch, .arg = s->setting };
        *t = (struct row_part){ .kind = RP_TEXT, .gap = 8, .s = v };
    }
    w_row(&r);
}

/* where row a's top sits in a given slot; ga, the gap row a ends on, is
   left out of the centring */
static int slot_top(const struct slotpos *s, int above, int f, int ha, int hb, int ga)
{
    int centred = s->focus - (ha - ga) / 2 - f * (ha + hb + ga) / 2 / 256;
    int anchored = s->top + 4 + above;      /* row 0 top for a list at rest */
    int t = lerp(anchored, centred, s->anchor);
    return lerp(t, MIN(anchored, centred), s->fol);
}

/* the rows of a list that is coming in arrive in a staircase, top row
   first; a negative step runs it backwards, for a list on its way out */
static int stagger_p(int st_ms, int st_step, int r)
{
    if (st_step == 0)
        return 256;
    int s = st_step < 0 ? -st_step : st_step;
    int p = ease(clampi((st_ms - MIN(r, 8) * s) * 256 / 160, 0, 256));
    return st_step < 0 ? 256 - p : p;
}

/* a label sits at the inset when its column is active and flushed right
   when it is passive; the position is resolved in each slot and the two
   results interpolated, because adding two rounded lerps lets the label
   turn back by a pixel as the column settles */
static int label_x(const struct slotpos *sa, const struct slotpos *sb,
                   int p, int indent, int tw)
{
    int la = sa->x + lerp(TEXT_INSET + indent, sa->w - TEXT_INSET - tw, sa->pas);
    int lb = sb->x + lerp(TEXT_INSET + indent, sb->w - TEXT_INSET - tw, sb->pas);
    return lerp(la, lb, p) - clip_x;
}

/* a thumbnail, its square held while it decodes */
static void draw_thumb(int x, int y, uint32_t key, uint32_t ukey, int32_t seek,
                       const char *file, int how, int alpha)
{
    struct cover cv;
    cover_get(key, ukey, seek, file, how, false, &cv);
    if (!cv.px || cv.fade < 256)
        fill(x, y, THUMB_S, THUMB_S, mix(C_BG, C_SURFACE, alpha));
    unsigned long t0 = NOW_US();
    if (cv.under)
        blit(cv.under, THUMB_S, x + clip_x, y + clip_y, THUMB_S, THUMB_S,
             alpha * cv.ufade / 256);
    if (cv.px)
        blit(cv.px, THUMB_S, x + clip_x, y + clip_y, THUMB_S, THUMB_S,
             alpha * cv.fade / 256);
    us_art += NOW_US() - t0;
}

/* a playlist's covers: the first track's on the second's, STACK_BX right
   and STACK_BY down. The front one casts a black shade, 1 px down and
   right; the back one its own shade, then a third cover's edge and that
   one's shade, both 1 px smaller. Those three are tones of whatever they
   lie on, the page or the selection: it, mixed with white or black to a
   set brightness, so its hue stays exactly its own. Only
   the right and bottom edge of each shows, so each tone reads the bare
   background. lines 0..256 fades shades and edge, which the covers shed
   as they fly apart to their rows */
enum { TN_SHADE, TN_EDGE, TN_FAR, TN_BLACK };

/* the tone t of colour c: c mixed with white to brighten it, or scaled
   towards black to darken it, until its luma reaches a line through the
   mock-up's values on white and the selection's on the device. A mix with
   white or black keeps the channels' ratios of differences, so the hue;
   saturation fades with the mix, as a tint's does */
static unsigned tone_of(unsigned c, int t)
{
    /* luma on white, and how much less per unit of c's luma below white
       (1/256) */
    static const short tl[3][2] = {
        { 47,  0 },             /* the back cover's shade */
        { 198, 121 },           /* a third cover's edge: dimmer than white,
                                   a step brighter than the selection */
        { 119, 79 },            /* its shade */
    };
    int r = RGB_UNPACK_RED(c), g = RGB_UNPACK_GREEN(c), b = RGB_UNPACK_BLUE(c);
    int y = (77 * r + 150 * g + 29 * b) >> 8;
    int yt = tl[t][0] - (255 - y) * tl[t][1] / 256;
    if (yt >= y)
    {
        int a = y < 255 ? (yt - y) * 256 / (255 - y) : 0;
        return LCD_RGBPACK(lerp(r, 255, a), lerp(g, 255, a), lerp(b, 255, a));
    }
    yt = MAX(yt, 0);
    return LCD_RGBPACK(r * yt / y, g * yt / y, b * yt / y);
}

/* a rectangle of the screen turned to tone t, at an opacity 0..256 */
static void fill_tone(int x, int y, int w, int h, int t, int alpha)
{
    unsigned a = alpha * 32 / 256;
    x += clip_x;
    y += clip_y;
    int x1 = MIN(x + w, bl_x1), y1 = MIN(y + h, bl_y1);
    x = MAX(x, bl_x0);
    y = MAX(y, bl_y0);
    if (!a || x >= x1 || y >= y1)
        return;
    for (int r = y; r < y1; r++)
    {
        fb_data *d = fb + r * fb_stride;
        for (int i = x; i < x1; i++)
            put_px(d + i, spread(tone_of(d[i], t)), a);
    }
}

/* the right and bottom edge of an n px square, what shows of it under
   the one above */
static void stack_edge(int x, int y, int n, int t, int alpha)
{
    if (t == TN_BLACK)
    {
        fill_a(x + n - 1, y, 1, n, LCD_BLACK, alpha);
        fill_a(x, y + n - 1, n - 1, 1, LCD_BLACK, alpha);
        return;
    }
    fill_tone(x + n - 1, y, 1, n, t, alpha);
    fill_tone(x, y + n - 1, n - 1, 1, t, alpha);
}

/* ukey: an episode's, key its own and ukey its show's */
static void draw_stack_back(int x, int y, uint32_t key, uint32_t ukey, const char *file,
                            int lines, int alpha)
{
    int la = lines * alpha / 256;
    if (la)
    {
        stack_edge(x + 4, y + 4, THUMB_S - 1, TN_FAR, la);
        stack_edge(x + 3, y + 3, THUMB_S - 1, TN_EDGE, la);
        stack_edge(x + 1, y + 1, THUMB_S, TN_SHADE, la);
    }
    draw_thumb(x, y, key, ukey, 0, file, ukey ? AH_EPISODE : AH_SETTING, alpha);
}

static void draw_stack_front(int x, int y, bool back, uint32_t key, uint32_t ukey,
                             const char *file, int lines, int alpha)
{
    int la = lines * alpha / 256;
    if (la && back)
        stack_edge(x + 1, y + 1, THUMB_S, TN_BLACK, la);
    draw_thumb(x, y, key, ukey, 0, file, ukey ? AH_EPISODE : AH_SETTING, alpha);
}

/* ---------- drawing: menu rows ---------- */
static const char *const pause_after_name[PAUSE_AFTER_NUM_MODES] = {
    "Off", "This Track", "This Album",
};

static int rating_now(void)
{
    struct mp3entry *id3 = playing_id3();
    return rate_edit ? rate_v : id3 ? clampi(id3->rating, 0, 10) : 0;
}

/* the rating's stars, under Rating; being set, the unlit ones show the
   row's ground through */
static void row_stars(const struct row *r, const struct row_part *p, int x, int y)
{
    (void)p;
    unsigned off = mix(C_BG, mix(C_SEP, mix(C_SEL, C_ONSEL, 96), r->cover), r->al);
    draw_stars(x, y + (font_h[F_ROW2] - 10) / 2, rating_now(),
               row_ink(rate_edit ? C_FG : C_MUTED, r->cover, r->al), off);
}

/* a label, cut with "..." to its room; two-line rows carry their value
   or the stars under it; Chapters opens a level */
static void draw_menu_row(struct column *c, int k, int x, int y, int w, int h,
                          int cover, int open, int a)
{
    struct item *it = &c->items[k];
    if (it->sort == MA_SEP)
    {
        fill(x, y + h / 2, w, 1, mix(C_BG, C_SEP, a));
        return;
    }
    struct row r = {
        .c = c, .k = k, .it = it, .x0 = x + TEXT_INSET + SEL_INDENT * open / 256,
        .xr = x + w - 8, .y = y, .h = h, .cover = cover, .al = a,
        .fnt = cover > 128 ? F_LISTB : F_LIST, .ink = C_FG,
        .two = row_tall(c, k), .scrolls = true,
    };
    if (it->sort == MA_CHAPTERS)
        r.trail[0] = (struct row_part){ .kind = RP_TEXT, .gap = 8, .s = ">" };
    if (it->sort == MA_PAUSE)
        r.sub = (struct row_part){ .kind = RP_TEXT,
                                   .s = pause_after_name[audio_get_pause_after()] };
    else if (it->sort == MA_RATING)
        r.sub = (struct row_part){ .kind = RP_CUSTOM, .draw = row_stars };
    w_row(&r);
}

static void cat_filters(const struct column *c, int k, struct column *n);

/* Add Tracks: of the tracks row k holds, how many are checked */
static void at_scan(const struct column *c, int k, struct acnt *a)
{
    struct tagcache_search tcs;
    struct column t;
    char fn[MAX_PATH];
    rb->memset(&t, 0, sizeof(t));
    cat_filters(c, k, &t);
    a->n = a->tot = 0;
    a->gen = addt.gen;
    if (rb->tagcache_search(&tcs, tag_title))
    {
        add_filters(&tcs, &t);
        while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
        {
            if (!rb->tagcache_retrieve(&tcs, tcs.idx_id, tag_filename, fn, sizeof(fn))
                || a->tot == 0xffff)
                continue;
            a->tot++;
            a->n += at_find(fn) >= 0;
        }
        rb->tagcache_search_finish(&tcs);
    }
    addt.scan_us = NOW_US();
}

/* a row that can be checked: a playlist's track once Select began, and
   in Add Tracks a track, or a row that holds some: all of them checked,
   or part */
enum { CK_NONE = -1, CK_OFF, CK_ON, CK_PART };
static int row_check(const struct column *c, int k)
{
    const struct item *it = &c->items[k];
    if (c->kind == K_PLTRACKS)
        return psel.on && !psel.moving ? psel_has(k) : CK_NONE;
    if (!addt.on || rc_prev(c, k))
        return CK_NONE;
    if (c->kind == K_TRACKS)
        return it->file && at_find(it->file) >= 0;
    uint32_t id = at_cid(c, k);
    if (!id)
        return CK_NONE;
    struct acnt *a = at_cnt(id);
    if (a->gen != addt.gen)
    {
        /* one read a frame: the others keep the mark they had */
        if (NOW_US() - addt.scan_us < 15000)
            addt.stale = true;
        else
            at_scan(c, k, a);
    }
    return !a->n ? CK_OFF : a->n >= a->tot ? CK_ON : CK_PART;
}

/* its mark, at the row's end: a ring, a disc with a check, or with a
   dash; the box's ink under the box */
#define PICK_W 16
static void list_pick(const struct row *r, const struct row_part *p, int x, int y)
{
    int cy = y + r->h / 2, al = r->al;
    if (p->v == CK_OFF)
    {
        fill_r(x, cy - 8, PICK_W, PICK_W, 8,
               mix(mix(C_BG, C_MUTED, 150), mix(C_SEL, C_ONSEL, 170), r->cover), al);
        fill_r(x + 2, cy - 6, PICK_W - 4, PICK_W - 4, 6, mix(C_BG, C_SEL, r->cover), al);
        return;
    }
    unsigned disc = mix(C_ACCENT, C_ONSEL, r->cover), ink = mix(C_ONSEL, C_SEL, r->cover);
    fill_r(x, cy - 8, PICK_W, PICK_W, 8, disc, al);
    if (p->v == CK_ON)
        w_check(x + 2, cy, ink, al);
    else
        fill(x + 4, cy - 1, 8, 2, mix(disc, ink, al));
}

/* a list row's lead: its thumbnail, a playlist's stack, New Playlist's
   plus on an empty cover */
static void list_thumb(const struct row *r, const struct row_part *p, int x, int y)
{
    (void)p;
    const struct column *c = r->c;
    const struct item *it = r->it;
    int h = r->h, rp = r->al;
    if ((c->kind == K_PLAYLISTS && it->sort == PL_NEW)
        || (c->kind == K_PLTRACKS && it->sort == PT_ADD))
    {
        int ty = y + (h - THUMB_S) / 2;
        unsigned on = mix(C_BG, C_MUTED, rp);
        fill(x, ty, THUMB_S, THUMB_S, mix(C_BG, C_SURFACE, rp));
        fill(x + THUMB_S / 2 - 7, ty + THUMB_S / 2 - 1, 14, 2, on);
        fill(x + THUMB_S / 2 - 1, ty + THUMB_S / 2 - 7, 2, 14, on);
    }
    else if (c->kind == K_PLAYLISTS || rc_prev(c, r->k)
             || (c == lift.c && psel.moving && r->k == c->sel))    /* the tracks moved as one */
    {
        int ty = y + (h - THUMB_S - STACK_DH) / 2;
        if (it->file2)
            draw_stack_back(x + STACK_BX, ty + STACK_BY, it->key2, 0, it->file2, 256, rp);
        draw_stack_front(x, ty, it->file2, it->key, 0, it->file, 256, rp);
    }
    /* In Progress: the episodes heard last, each one's own on its show's */
    else if (ip_row(c, r->k))
    {
        int ty = y + (h - THUMB_S - STACK_DH) / 2;
        if (it->file2)
            draw_stack_back(x + STACK_BX, ty + STACK_BY, ep_key(it->file2), it->key2,
                            it->file2, 256, rp);
        draw_stack_front(x, ty, it->file2, ep_key(it->file), it->key, it->file, 256, rp);
    }
    /* episodes under way, and in Up next: each one's own, embedded first,
       on its show's */
    else if (c->kind == K_EPISODES || (c->kind == K_QUEUE && it->file && is_episode(it->file)))
        draw_thumb(x, y + (h - THUMB_S) / 2, ep_key(it->file), it->key, 0, it->file,
                   AH_EPISODE, rp);
    else
        draw_thumb(x, y + (h - THUMB_S) / 2, it->key, 0,
                   c->kind == K_BOOKS || c->kind == K_TRACKS ? 0 : it->seek, it->file,
                   c->kind == K_SHOWS || c->kind == K_BOOKS ? AH_SHOW : AH_SETTING, rp);
}

/* the language in use: a check, the box's ink under the box */
static void list_check(const struct row *r, const struct row_part *p, int x, int y)
{
    (void)p;
    w_check(x, y + r->h / 2, mix(C_ACCENT, C_ONSEL, r->cover), r->al);
}

/* a list row's trail: an episode's state, a dot when new, a ring filled
   with what was heard when under way; a book's or a chapter's, that same
   ring. Both are 10 px across, so a row's end keeps its shape whatever
   the state */
static void list_state(const struct row *r, const struct row_part *p, int x, int y)
{
    (void)p;
    const struct column *c = r->c;
    const struct item *it = r->it;
    /* the gap to the label is EP_W's slack, the indent p's extra width:
       the marker sits between them */
    int cx = x + EP_W - 5, cy = y + r->h / 2, rp = r->al;
    unsigned on = mix(C_ACCENT, C_ONSEL, r->cover);
    if (it->sort == EP_NEW)
        w_dot(cx, cy, EP_DOT, on, rp);
    else
    {
        /* a book: heard of its length, which is in at */
        int32_t done = c->kind == K_BOOKS ? it->at - it->len : it->at;
        int32_t all = c->kind == K_BOOKS ? it->at : it->len;
        w_ring(cx, cy, EP_RING, EP_STROKE, done, all, on, EP_TRACK, rp);
    }
}

/* where a list's block sits: at the inset when the column is active,
   flushed right when passive */
struct list_place { const struct slotpos *sa, *sb; int p, indent, dx; };
static int list_place(const struct row *r, int w)
{
    const struct list_place *lp = r->ctx;
    return label_x(lp->sa, lp->sb, lp->p, lp->indent, w) + lp->dx;
}

/* st_step 0: no staircase, the rows fade in place by alpha */
static void draw_column(struct column *c, const struct slotpos *sa,
                        const struct slotpos *sb, int p, int act, int alpha,
                        int st_ms, int st_step)
{
    int sx = lerp(sa->x, sb->x, p), w = lerp(sa->w, sb->w, p);
    int stop = lerp(sa->top, sb->top, p), spas = lerp(sa->pas, sb->pas, p);
    if (sx >= LCD_WIDTH || sx + w <= 0 || c->count == 0)
        return;
    use_clip(0, stop, LCD_WIDTH, LCD_HEIGHT - stop);
    int ox = sx - clip_x;

    /* row tops around the animated position: the vertical position is
       resolved in each slot and the two results interpolated, so the list
       travels in a straight line instead of following a mix of anchors */
    int a = clampi(c->pos >> 8, 0, c->count - 1);
    int f = c->pos & 255;
    int ha = row_h(c, a);
    int hb = a + 1 < c->count ? row_h(c, a + 1) : ha;
    int above = 0;
    for (int i = 0; i < a; i++)
        above += row_h(c, i);
    int ga = pq_gap(c, a);
    int top_a = lerp(slot_top(sa, above, f, ha, hb, ga),
                     slot_top(sb, above, f, ha, hb, ga), p) - clip_y;

    /* walk up to the first visible row */
    int k = a, y = top_a;
    while (k > 0 && y > -ROW2_SEL_H)
    {
        k--;
        y -= row_h(c, k);
    }
    bool cut = y < 0;           /* a row runs up past the cut edge */

    /* the selection box slides from row to row, one row high: the height
       of the rows it is between */
    int bh = lerp(row_sel_k(c, a), row_sel_k(c, MIN(a + 1, c->count - 1)), f);
    if (a == c->sel && panel_slider(c, a) && edit_p)
        bh = row_h(c, a);
    int by = row_is_header(c, a) ? top_a + ha : top_a + f * ha / 256;
    /* rows arrive from a short offset but leave for good: they travel to
       the right edge, clearing the slot the column behind slides into */
    int dist = !st_step ? 0 : st_step < 0 ? LCD_WIDTH - ox : 72;
    int bp = st_step ? stagger_p(st_ms, st_step, a - k) : alpha;
    if (bp)
        fill_r(ox + dist * (256 - bp) / 256, by, w, bh, met->radius,
               mix(C_BG, mix(C_PASSIVE, C_SEL, act), bp), 256);

    for (int r = 0; k < c->count && y < LCD_HEIGHT - clip_y; y += row_h(c, k), k++, r++)
    {
        int gap = pq_gap(c, k);
        int h = row_h(c, k) - gap;
        int raw = row_cover(c, k);
        int cover = raw * act / 256;
        int open = row_open(c, k);
        int rp = st_step ? stagger_p(st_ms, st_step, r) : alpha;
        int rx = ox + dist * (256 - rp) / 256;
        if (!rp)
            continue;
        if (gap)
            fill(rx + 8, y + h + gap / 2, w - 16, 1, mix(C_BG, C_SEP, rp));

        if (c->kind == K_PANEL)
        {
            draw_panel_row(c, k, rx, y, w, h, cover, open, rp);
            continue;
        }
        if (c->kind == K_MENU)
        {
            draw_menu_row(c, k, rx, y, w, h, cover, open, rp);
            continue;
        }

        /* label: left with the selection's indent when active, flushed
           right and muted when passive, bold where the box is, cut with
           "..." when too long; the second line in small muted type */
        struct item *it = &c->items[k];
        if (!it->name)
        {
            if (c->review)
                review_fill(c, k);
            else
                queue_fill(c, k);
        }
        unsigned ink = mix(C_FG, C_MUTED, spas * (256 - raw) / 256);
        int fnt = raw > 128 ? F_LISTB : F_LIST;
        /* the indent belongs to the active end of the blend below; scaling
           it by the blend too makes the label drift right while the column
           still slides left, a visible hitch on its last pixels */
        int indent = SEL_INDENT * open / 256;
        /* an album's thumbnail leads its label: the two move as one block */
        int th = lead_w(c);
        /* an episode's state closes its row: a dot when new, a ring under
           way; a book's or a chapter's, a ring under way. It keeps the
           label's inset on its own side, the selection's indent included,
           so both margins stay equal as the row slides */
        int ew = c->kind == K_EPISODES || c->kind == K_BOOKS || c->kind == K_CHAPTERS
                 ? EP_W + indent : 0;
        /* the category's label is on its way to the title; In Progress's
           alone, its stack and its count go with the list */
        bool morphing = sets_morph && c == &cols[0] && k == c->sel;
        if (morphing && section == H_SETTINGS)
            continue;
        struct list_place lp = { sa, sb, p, indent, rx - ox };
        struct row r = {
            .c = c, .k = k, .it = it, .x0 = rx + TEXT_INSET + indent,
            .xr = rx + w - TEXT_INSET, .y = y, .h = h, .cover = cover, .al = rp,
            .fnt = fnt, .ink = ink, .two = c->two, .scrolls = true,
            .place = list_place, .ctx = &lp, .nolabel = morphing,
        };
        /* covers on their way between a playlist's stack and its rows are
           drawn by the flight */
        bool flying = ((c->kind == K_PLAYLISTS || ip_row(c, k)) && stack_pair && k == c->sel)
                      || ((c->kind == K_PLTRACKS || ip_list(c)) && k < 2
                          && (stack_pair >> k & 1))
                      || (art_fly && c == &cols[depth] && k == c->sel);
        if (th)
            r.lead = (struct row_part){ .kind = flying ? RP_SPACE : RP_CUSTOM, .w = th,
                                        .draw = list_thumb };
        /* passive, the labels flush right run where the state is */
        if (ew)
            r.trail[0] = (struct row_part){
                .kind = spas < 128 && (it->sort == EP_PROG
                                       || (it->sort == EP_NEW && c->kind == K_EPISODES))
                        ? RP_CUSTOM : RP_SPACE,
                .w = ew, .draw = list_state };
        /* the language in use, checked */
        if (c->kind == K_LANGS && !rb->strcmp(it->file, rb->global_settings->lang_file))
            r.trail[0] = (struct row_part){ .kind = RP_CUSTOM, .w = CHECK_W,
                                            .draw = list_check };
        int ck = row_check(c, k);
        if (ck != CK_NONE)
            r.trail[0] = (struct row_part){ .kind = spas < 128 ? RP_CUSTOM : RP_SPACE,
                                            .w = PICK_W, .gap = 8, .v = ck,
                                            .draw = list_pick };
        char sbuf[96];
        const char *sub = c->two ? row_sub(c, it, sbuf, sizeof(sbuf)) : NULL;
        if (sub)
        {
            /* made now: measured now */
            r.sub = (struct row_part){ .kind = RP_TEXT, .s = sub };
            r.sub_fit = true;
            r.sub_fresh = sub == sbuf;
        }
        w_row(&r);
        /* the row being moved, in Up next or the playlists: up and down
           marks on its end */
        if (k == c->sel && c == lift.c)
        {
            unsigned m = row_ink(C_FG, cover, rp);
            int mx = rx + w - TEXT_INSET - 8, cy = y + h / 2;
            for (int i = 0; i < 5; i++)
            {
                fill(mx - i, cy - 9 + i, 2, 2, m);
                fill(mx + i, cy - 9 + i, 2, 2, m);
                fill(mx - i, cy + 8 - i, 2, 2, m);
                fill(mx + i, cy + 8 - i, 2, 2, m);
            }
        }
    }
    use_full();
    /* soft edge where the list is cut */
    if (cut)
        fade_band(sx, sx + w, stop, FADE_H, FADE_SOLID);
}

/* ---------- drawing: chrome ---------- */
/* at an opacity: the parts never overlap, so none is blended twice */
static void draw_note(int x, int y, int w, int h, unsigned col, int a)
{
    int cx = x + w / 2, cy = y + h / 2;
    fill_a(cx - 2, cy - 16, 4, 26, col, a);     /* stem */
    fill_a(cx + 2, cy - 16, 10, 7, col, a);     /* flag */
    fill_a(cx - 11, cy + 4, 9, 9, col, a);      /* head */
    fill_a(cx - 2, cy + 10, 2, 3, col, a);      /* head, under the stem */
}

static void draw_statusbar(int w)
{
    char buf[12];
    struct tm *tm = rb->get_time();
    use_full();
    fill(0, 0, w, SB_H, C_BG);
    int st = rb->audio_status();
    if (st & AUDIO_STATUS_PLAY)
    {
        if (st & AUDIO_STATUS_PAUSE)
        {
            fill(8, 4, 2, 8, C_FG);
            fill(12, 4, 2, 8, C_FG);
        }
        else
        {
            rb->lcd_set_foreground(C_FG);
            for (int i = 0; i < 4; i++)
            {
                rb->lcd_vline(8 + i * 2, 4 + i, 11 - i);
                rb->lcd_vline(9 + i * 2, 4 + i, 11 - i);
            }
        }
    }
    /* battery, percentage, time: right-aligned to the bar's own width */
    int lvl = clampi(rb->battery_level(), 0, 100);
    int bx = w - 28;
    rb->lcd_set_foreground(C_FG);
    rb->lcd_drawrect(bx, 3, 18, 10);
    fill(bx + 18, 6, 2, 4, C_FG);
    fill(bx + 2, 5, 14 * lvl / 100, 6, C_FG);
    rb->snprintf(buf, sizeof(buf), "%d%%", lvl);
    text_right(bx - 4, 1, buf, F_CAP, C_FG);
    rb->snprintf(buf, sizeof(buf), "%02d:%02d", tm ? tm->tm_hour : 0, tm ? tm->tm_min : 0);
    text_right(bx - 4 - text_w("100%", F_CAP) - 6, 1, buf, F_CAP, C_FG);
}

/* title per level: a muted prefix then the name; a section is titled by
   its entry on home, a settings category and In Progress by the section
   then their name */
static const char *sub_pre(void)
{
    return section == H_SETTINGS ? "Settings " : "Podcasts ";
}
static void title_of(int d, const char **pre, const char **name)
{
    *pre = "";
    if (d < 0)
    {
        /* the picker's own title, kept by the scene leaving addt_close:
           the live state is the playlist's again */
        *name = "Add Tracks";
        return;
    }
    *name = addt.on ? "Add Tracks" : home_names[section];
    if (d >= 1 && subtitled())
    {
        *pre = sub_pre();
        *name = cols[0].items[cols[0].sel].name;
    }
}

/* where the selected row's label rests on level 0: what its part of the
   title grows from */
static void sub_label_at(int *x, int *y)
{
    const struct column *c = &cols[0];
    struct slotpos s = slot(0, 0);
    int above = 0;
    for (int i = 0; i < c->sel; i++)
        above += row_h(c, i);
    int h = row_h(c, c->sel), rh = h - pq_gap(c, c->sel);
    int top = slot_top(&s, above, 0, h, h, pq_gap(c, c->sel));
    *x = s.x + TEXT_INSET + SEL_INDENT + lead_w(c);
    *y = top + (c->two ? (rh - lead(F_LIST) - font_h[F_ROW2]) / 2
                       : (rh - font_h[F_LIST]) / 2);
}

/* ---------- toasts ---------- */
/* What the core and the interface tell: a dark block at the bottom, an
   icon (the kind's colour; the kind's glyph, or the message's own) and
   one or two lines. It rises in, holds its kind's time, fades out; a new
   one replaces it. In the interface it never blocks: the buttons act on
   the screen below. Over a core screen it holds the core's thread, as
   the core's splash did, and gives the screen back as it found it. A
   wait (the core's splash left up while it works, or its progress bar)
   is drawn at once and stays until the screen is drawn again. */
#include "shell/toast_art.h"    /* the keyboard's and the battery's marks */

static struct toast toast;
static bool toast_on;
static bool live;           /* the interface's loop has the screen */
static bool wait_shown;     /* a wait drawn over the frame: the next one clears it */

/* the interface's own: shown over its frames from the next one */
static void toast_show(int kind, int icon, const char *title, const char *detail)
{
    toast.kind = kind;
    toast.icon = icon;
    toast.bar = -1;
    rb->strlcpy(toast.title, title, sizeof(toast.title));
    rb->strlcpy(toast.detail, detail ? detail : "", sizeof(toast.detail));
    toast.env = toast_env(kind, NOW_US());
    toast_on = true;
}

/* coming in or fading out: frames to draw */
static bool toast_moving(unsigned long now)
{
    return toast_on && env_moving(&toast.env, now);
}

/* over the frame just drawn */
static void toast_frame(unsigned long now)
{
    int dy, vis;
    if (!toast_on)
        return;
    if (!toast_at(&toast.env, now, &dy, &vis))
        toast_on = false;
    else
        toast_draw(&toast, dy, vis);
}

/* the core's playlist would not start: the file it keeps the queue in
   could not be written, or the playlist asked for read */
static void play_failed(bool reading)
{
    toast_show(TK_ERROR, TI_KIND, "Can't start playback",
               reading ? "The playlist couldn't be read"
                       : "The playlist file couldn't be written");
}

/* ---------- the database being built: a bar in the header ---------- */
/* -1: not at work; else how far, 0..256, or BAR_UNKNOWN */
static int db_progress(void)
{
    struct tagcache_stat *st = rb->tagcache_get_stat();
    if (!st)
        return -1;
    if (st->commit_step > 0)
        return (st->commit_step - 1) * 256 / MAX(1, tagcache_get_max_commit_step());
    if (st->ready || st->processed_entries <= 0)
        return -1;
    return st->progress >= 0 ? st->progress * 256 / 100 : BAR_UNKNOWN;
}

/* the same, an update scan included: it counts no files ahead */
static int db_wait(void)
{
    int w = db_progress();
    struct tagcache_stat *st = rb->tagcache_get_stat();
    return w == -1 && st && st->updating ? BAR_UNKNOWN : w;
}

/* the database at work, or its last changes not yet taken in: a list
   read now could miss them */
static bool db_pending(void)
{
    struct tagcache_stat *st = rb->tagcache_get_stat();
    return db_wait() != -1 || (st && st->generation != db_gen_seen);
}

/* Music's, the shows' and the books' headers: while the database works,
   their count line says so, its bar after it */
static void hdr_db(int d)
{
    int w = db_wait();
    if (w == -1)
        return;
    rb->strlcpy(hdrs[d].count, "Updating library", sizeof(hdrs[d].count));
    hdrs[d].busy = true;
    hdrs[d].wait = w;
}

static void draw_title(int x, int d, int alpha)
{
    const char *pre, *name;
    title_of(d, &pre, &name);
    if (pre[0])
    {
        text_a(x, TITLE_Y, pre, F_TITLE, C_MUTED, alpha);
        x += text_w(pre, F_TITLE);
    }
    text_a(x, TITLE_Y, name, F_TITLE, C_FG, alpha);
}

static void draw_count(int d, int x, int y, int alpha)
{
    const struct header *h = &hdrs[d];
    if (h->count[0])
        text_a(x, y, h->count, F_SUB, h->hot ? C_ACCENT : C_MUTED, alpha);
    if (h->busy)        /* the work under way, after its name */
        w_bar(x + text_w(h->count, F_SUB) + 8,
              y + (font_h[F_SUB] - BAR_H) / 2 + 1, HDR_BAR_W, BAR_H, 0, h->wait, 256,
              mix(C_BG, C_TRACK, alpha), mix(C_BG, C_ACCENT, alpha));
}

static void draw_header(int d, int x, int y, int alpha)
{
    const struct header *h = &hdrs[d];
    for (int l = 0; l < h->lines; l++, y += lead(h->font))
        text_a(x, y, h->ctx[l], h->font, C_FG, alpha);
    if (h->sub[0])
    {
        text_a(x, y, h->sub, F_SUB, C_FG, alpha);
        y += lead(F_SUB);
    }
    if (!h->apart)
        draw_count(d, x, y, alpha);
}

/* ---------- scrolling text ---------- */
static bool col_moving(const struct column *c);

/* the focused list at rest, nothing over it */
static bool row_scrolls(const struct column *c)
{
    if (!rb->global_settings->shell_scroll || tk_on || view || vol_shown || qs_open
        || lift.c || editing || col_moving(c))
        return false;
    if (np_open)
        return qm_open ? c == &qmcol : q_open && c == &qcol;
    return home_on ? c == &hcol : c == &cols[depth];
}

/* ---------- drawing: Now Playing panel ---------- */
/* a volume as the overlay words it, 0..100 */
static int vol_pct(int v)
{
    int vmin = rb->sound_min(SOUND_VOLUME), vmax = rb->sound_max(SOUND_VOLUME);
    return (v - vmin) * 100 / (vmax - vmin);
}

/* the playing track's entry, read without the audio thread's lock: the
   entry audio_current_track() returns lives at a fixed address, but the
   call itself refreshes it under id3_mutex and can wait seconds on the
   audio thread's disk I/O mid-buffering — the loop asks every pass. The
   address is taken once, at setup while audio is idle; a field caught
   mid-rewrite lasts one frame. */
static struct mp3entry *live_id3;

static struct mp3entry *playing_id3(void)
{
    if (!(rb->audio_status() & AUDIO_STATUS_PLAY))
        return NULL;
    if (!live_id3)
        live_id3 = rb->audio_current_track();
    return live_id3;
}

/* brightness glides: the wheel moves the target (the saved setting), the
   applied value closes a quarter of the gap each beat — far is fast, near
   is slow — so the cursor and the backlight follow the hand's pace and
   settle without trailing, and a stalled frame delays nothing: the next
   beat catches up */
#define LIGHT_UNIT_US 10000     /* the pursuit's beat, 10 ms */
static int light_cur = -1;
static unsigned long light_t;   /* the sweep's clock, loop time */
static bool light_sync;         /* easing just began: set the clock first */
static bool light_easing(void)
{
    return light_cur >= 0 && light_cur != rb->global_settings->brightness;
}
static bool light_step(unsigned long t)
{
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    if (!light_easing())
        return false;
    if (light_sync)
    {
        light_sync = false;     /* the loop may have slept until the event */
        light_t = t;
        return true;
    }
    int units = (int)((t - light_t) / LIGHT_UNIT_US);
    if (units)
    {
        light_t += (unsigned long)units * LIGHT_UNIT_US;
        int tgt = rb->global_settings->brightness;
        while (units-- && light_cur != tgt)
        {
            int d = tgt - light_cur;
            int mag = (d < 0 ? -d : d) / 4;
            if (!mag)
                mag = 1;
            light_cur += d < 0 ? -mag : mag;
        }
        rb->backlight_set_brightness(light_cur);
    }
    return true;    /* a frame shows the gauge's position, easing goes on */
#else
    (void)t;
    return false;
#endif
}

static int light_pct(void)
{
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    int v = light_easing() ? light_cur : rb->global_settings->brightness;
    return (v - MIN_BRIGHTNESS_SETTING) * 100
           / (MAX_BRIGHTNESS_SETTING - MIN_BRIGHTNESS_SETTING);
#else
    return 100;
#endif
}

/* the track a cover node looks in: the playing or the resume track for NP
   covers, an episode for a show's, NULL for an album's (its tracks are
   searched); false: none */
static bool node_path(const struct node *n, const char **path)
{
    *path = NULL;
    if (n->rect.seek == -4)
    {
        const struct epart *e = ep_art_of(n->rect.key);
        *path = e ? e->path : NULL;
        return e;
    }
    if (n->rect.seek == -3)
    {
        *path = pod_art_path;
        return true;
    }
    if (n->rect.seek == -2)
    {
        *path = resume_path;
        return resume_ok;
    }
    if (n->rect.seek == -5)
    {
        *path = pend_id3.path;
        return pend_on;
    }
    if (n->rect.seek < 0)
    {
        struct mp3entry *id3 = playing_id3();
        if (!id3)
            return false;
        *path = id3->path;
    }
    return true;
}

static int node_how(const struct node *n)
{
    if (n->rect.ukey)
        return AH_EPISODE;
    if (n->rect.seek == -3)
        return AH_SHOW;
    /* the track playing or to resume: a book's is looked for as the
       books' list looks for it, the cache holding one cover per key */
    const char *path;
    if (n->rect.seek < 0 && node_path(n, &path) && path && is_book_file(path))
        return AH_SHOW;
    return AH_SETTING;
}

/* a cover node's pixels */
static void node_art(const struct node *n, struct cover *c)
{
    const char *path;
    if (!node_path(n, &path))
    {
        *c = (struct cover){ .key = n->rect.key, .fade = 256, .none = true };
        return;
    }
    cover_get(n->rect.key, n->rect.ukey, n->rect.seek, path, node_how(n), true, c);
}

/* the full-size cover of a node drawn larger than the cache's covers */
static const fb_data *node_hero(const struct node *n, int w8, int *fade)
{
    const char *path;
    if (w8 <= ART_S * 256 || !node_path(n, &path))
        return NULL;
    /* an episode without a cover: its show's */
    if (n->rect.ukey && art_known_none(n->rect.key))
        return hero_get(n->rect.ukey, n->rect.seek, path, AH_SHOW, fade);
    return hero_get(n->rect.key, n->rect.seek, path, node_how(n), fade);
}

/* the cover between two nodes, its rectangle in 1/256 px and cut above
   y_cut and left of x_cut; with two different albums the second fades in
   over the first.
   The volume ring goes over it while the wheel is in use. On home's panel
   its empty square is the panel's own colour. */
static void draw_art(const struct node *na, const struct node *nb, int mixp,
                     int x8, int y8, int w8, int h8, int a, int x_cut, int y_cut)
{
    int vv = vol_vis();
    int cov = a * (256 - vv / 2) / 256;
    /* on home's panel the cover crosses the other entries' contents:
       its square and note go at their opacity over them */
    bool pan = na->rect.panel && nb->rect.panel;
    unsigned bg = mix(pan ? C_SURFACE : C_BG, C_SURFACE, cov);
    int ia = a * (256 - vv) / 256;          /* the cover gives way to the ring */
    bool two = na->rect.key != nb->rect.key;
    struct cover ca = { 0 }, cb;
    node_art(nb, &cb);
    if (two)
        node_art(na, &ca);
    const fb_data *pa = ca.px, *pb = cb.px;
    int fa = ca.fade, fb = cb.fade;
    bool nonea = two && ca.none, noneb = cb.none;
    /* larger than the cache's covers: the full-size one fades in over the
       scaled-up one, which goes once it is opaque */
    int fh = 0;
    const fb_data *ph = node_hero(nb, w8, &fh);
    if (!two)
        mixp = 256;
    int la = pb || ph ? 256 : 256 - mixp;   /* the first layer, under the second */
    bool solid = ia == 256 && ((pa && fa == 256 && la == 256)
                               || (!pa && ((pb && fb == 256) || (ph && fh == 256))
                                   && mixp == 256));

    int x = x8 >> 8, y = y8 >> 8, w = (x8 + w8 + 255) / 256 - x, h = (y8 + h8 + 255) / 256 - y;
    int top = MAX(y, y_cut), left = MAX(x, x_cut);
    if (y + h <= top || x + w <= left)
        return;
    if (solid)
        ;
    else if (pan)
        fill_a(left, top, x + w - left, y + h - top, C_SURFACE, cov);
    else
        fill(left, top, x + w - left, y + h - top, bg);
    int sx0 = bl_x0, sy0 = bl_y0;
    bl_x0 = MAX(bl_x0, x_cut);
    bl_y0 = MAX(bl_y0, y_cut);
    int aa = ia * la / 256, ab = ia * mixp / 256;
    if (ca.under)
        blit_cover(ca.under, ART_S, ca.ukey, x8, y8, w8, h8, aa * ca.ufade / 256);
    if (pa)
        blit_cover(pa, ART_S, ca.key, x8, y8, w8, h8, aa * fa / 256);
    if (cb.under && (!ph || fh < 256))
        blit_cover(cb.under, ART_S, cb.ukey, x8, y8, w8, h8, ab * cb.ufade / 256);
    if (pb && (!ph || fh < 256))
        blit_cover(pb, ART_S, cb.key, x8, y8, w8, h8, ab * fb / 256);
    if (ph)
        blit_cover(ph, HERO_S, nb->rect.key, x8, y8, w8, h8, ab * fh / 256);
    /* the theme's round corners, but where the cover fills home's panel */
    int rr = ((na->rect.panel ? 0 : met->radius) * (256 - mixp)
              + (nb->rect.panel ? 0 : met->radius) * mixp) / 256;
    if (rr)
        round_out(x, y, w, h, rr, C_BG);
    bl_x0 = sx0;
    bl_y0 = sy0;
    /* no cover at all: the note, on the part in view */
    if (mixp >= 128 ? noneb : nonea)
        draw_note(left, MAX(top, 0), MIN(x + w, LCD_WIDTH) - left, y + h - MAX(top, 0),
                  pan ? C_MUTED : mix(bg, C_MUTED, ia), pan ? ia : 256);
    if (!vv)
        return;
    w_volume(x + w / 2, y + 50, vol_pct(rb->global_status->volume),
             vol_pct(rb->global_settings->volume_limit), bg, vv * a / 256);
}

static void draw_np_meta(int x0, int y, int a)
{
    struct mp3entry *id3 = shown_id3();
    char buf[64], l[2][64];
    int lines;
    /* resuming: the track is not loaded yet, its tags are known */
    bool waiting = !id3 && resume_ok;
    if (waiting)
        id3 = &resume_id3;
    /* a book's chapter: its name, the book's author and title, where the
       book stands */
    int ch = id3 && !waiting ? book_live_at(&bcol, id3) : -1;
    const char *title = ch >= 0 ? bcol.items[ch].name
                      : id3 && id3->title ? id3->title
                      : waiting ? leaf_name(resume_path)
                      : id3 ? leaf_name(id3->path) : "Nothing playing";
    int rest;
    wrap2(title, F_HEAD, 164, l, &lines, &rest);
    /* the cut line scrolls, on Now Playing at rest */
    bool scroll = rest >= 0 && a == 256 && np_open && !q_open && !tk_on && !view
                  && !vol_shown && !qs_open;
    for (int i = 0; i < lines; i++, y += font_h[F_HEAD])
        if (!(scroll && i == (rest > 0)
              && scr_text(SCR_NP, (uintptr_t)title + rest, x0 + 140, y, 164,
                          title + rest, F_HEAD, mix(C_BG, C_FG, a))))
            text(x0 + 140, y, l[i], F_HEAD, mix(C_BG, C_FG, a));
    y += 2;
    if (!id3)
        return;
    const char *ar = ch >= 0 ? (bcol.author ? bcol.author : "") : id3->artist ? id3->artist : "";
    const char *alb = ch >= 0 ? (bcol.title ? bcol.title : "") : id3->album ? id3->album : "";
    text(x0 + 140, y, fitted(ar, fit_len(ar, F_SUB, 164)), F_SUB, mix(C_BG, C_FG, a));
    y += font_h[F_SUB] + 2;
    text(x0 + 140, y, fitted(alb, fit_len(alb, F_SUB, 164)), F_SUB, mix(C_BG, C_MUTED, a));
    y += font_h[F_SUB] + 8;
    if (ch >= 0)
    {
        int m = bcol.count > 1 ? rb->snprintf(buf, sizeof(buf), "Chapter %d of %d \xc2\xb7 ",
                                              ch + 1, bcol.count) : 0;
        long left = book_left(&bcol);
        left_str(buf + m, sizeof(buf) - m, left ? EP_PROG : EP_DONE, left, true);
        text(x0 + 140, y, fitted(buf, fit_len(buf, F_CAP, 164)), F_CAP, mix(C_BG, C_MUTED, a));
        return;
    }
    if (waiting || pend_on)     /* the queue is not this track's yet */
        return;
    rb->snprintf(buf, sizeof(buf), "%d of %d",
                 rb->playlist_get_display_index(), rb->playlist_amount());
    text(x0 + 140, y, buf, F_CAP, mix(C_BG, C_MUTED, a));
}

/* the playing book's chapter at el ms when it is a part of the file */
static const struct item *file_chapter(const struct mp3entry *id3, long el)
{
    int k = chapter_at(&bcol, id3, el);
    return k >= 0 && bcol.items[k].seek >= 0 ? &bcol.items[k] : NULL;
}

/* transport; a lookup thickens the bar and moves a thumb */
static void draw_np_prog(int x0, int y, int a)
{
    struct mp3entry *id3 = shown_id3();
    char buf[32];
    unsigned long el = id3 ? id3->elapsed : 0, len = id3 ? id3->length : 0;
    if (!id3 && resume_ok)
    {
        /* a resume shown before PLAY starts it: the bar stands where
           playback will pick up */
        el = rb->global_status->resume_elapsed;
        len = resume_id3.length;
    }
    if (seek_on)
        el = seek_ms;
    /* a chapter of a file: its own part of it */
    const struct item *fc = file_chapter(id3, el);
    if (fc)
    {
        el = el > (unsigned long)fc->seek ? MIN(el - fc->seek, (unsigned long)fc->len) : 0;
        len = fc->len;
    }
    int th = met->prog_h + (seek_on ? 2 : 0), ty = y + 2 - th / 2;
    int r = met->radius ? th / 2 : 0;
    w_bar(x0 + 16, ty, 288, th, r, el, len,
          mix(C_BG, C_SURFACE, a), mix(C_BG, C_ACCENT, a));
    if (seek_on)
    {
        int fw = len ? (int)(288ull * el / len) : 0;
        fill_r(x0 + 16 + MIN(fw, 284), y - 5, 4, 14, r ? 2 : 0, mix(C_BG, C_FG, a), 256);
    }
    rb->snprintf(buf, sizeof(buf), "%lu:%02lu", el / 60000, el / 1000 % 60);
    text(x0 + 16, y + 10, buf, seek_on ? F_LISTB : F_CAP,
         mix(C_BG, seek_on ? C_FG : C_MUTED, a));
    unsigned long rem = len > el ? len - el : 0;
    rb->snprintf(buf, sizeof(buf), "-%lu:%02lu", rem / 60000, rem / 1000 % 60);
    text_right(x0 + 304, y + 10, buf, F_CAP, mix(C_BG, C_MUTED, a));
}

/* a reproducible button: its caption, the value it shows (text, or a
   gauge when val is NULL), what the wheel does, what the click does.
   arg picks the setting for the shared handlers. A surface places its
   buttons on a grid, in reading order; PREV/NEXT walk them, round the
   end; the wheel and the click always go to the one in focus. The
   quick screens and Now Playing's bottom row are made of these. */
struct qs_btn {
    const char *cap;
    const char *(*val)(int arg, char *buf, size_t n);
    int (*gauge)(int arg);          /* 0-256 */
    void (*step)(int arg, int d);   /* the wheel, d = signed notches */
    void (*act)(int arg);           /* the click */
    signed char arg;
    unsigned char chev;             /* leads to another screen */
};
static void qs_cell(int x, int y, int w, const char *cap, const char *val, int fr,
                    bool chev, bool on, int a);

/* the speed is the core's spoken-word speed: its chip is there only while
   a podcast or an audiobook plays */
static int np_nchips(void)
{
    struct mp3entry *id3 = shown_id3();
    return id3 && rb->dsp_timestretch_available()
           && rb->path_matches_autoresume(id3->path) ? NCHIPS : NCHIPS - 1;
}

static const char *npb_shuffle_val(int arg, char *buf, size_t n)
{
    (void)arg; (void)buf; (void)n;      /* the setting says Yes / No */
    return rb->global_settings->playlist_shuffle ? "On" : "Off";
}
static void npb_shuffle_act(int arg)
{
    (void)arg;
    rb->option_select_next_val(chip_set[0], false, true);
    rb->settings_save();
}
/* the wheel stops at the ends: right of On, left of Off, nothing moves */
static void npb_shuffle_step(int arg, int d)
{
    if (rb->global_settings->playlist_shuffle != (d > 0))
        npb_shuffle_act(arg);
}

static const char *npb_repeat_val(int arg, char *buf, size_t n)
{
    (void)arg;
    return rb->option_get_valuestring(chip_set[1], buf, n,
                                      rb->global_settings->repeat_mode);
}
/* off, one, all: the wheel widens the repeat as it goes right */
static const signed char repeat_ring[] = { REPEAT_OFF, REPEAT_ONE, REPEAT_ALL };
static int npb_repeat_at(void)
{
    return rb->global_settings->repeat_mode == REPEAT_OFF ? 0
         : rb->global_settings->repeat_mode == REPEAT_ONE ? 1 : 2;
}
static void npb_repeat_go(int at)
{
    int m = repeat_ring[at];
    if (m == rb->global_settings->repeat_mode)
        return;
    rb->global_settings->repeat_mode = m;
    if (chip_set[1]->choice_setting->option_callback)
        chip_set[1]->choice_setting->option_callback(m);
    rb->settings_save();
}
/* the wheel stops at the ends; the click goes round */
static void npb_repeat_step(int arg, int d)
{ (void)arg; npb_repeat_go(clampi(npb_repeat_at() + (d < 0 ? -1 : 1), 0, 2)); }
static void npb_repeat_act(int arg)
{ (void)arg; npb_repeat_go((npb_repeat_at() + 1) % 3); }

static const char *npb_speed_val(int arg, char *buf, size_t n)
{
    (void)arg; (void)buf; (void)n;
    static const char *const speeds[] = { "1x", "1.25x", "1.5x", "1.75x", "2x" };
    return speeds[clampi((rb->global_settings->podcast_speed - 100) / 25, 0, 4)];
}
static void npb_speed_set(int v)
{
    rb->global_settings->podcast_speed = v;
    rb->dsp_set_timestretch(PITCH_SPEED_100 * v / 100);
    rb->settings_save();
}
/* the wheel stops at the ends; the click goes round */
static void npb_speed_step(int arg, int d)
{ (void)arg; npb_speed_set(clampi(rb->global_settings->podcast_speed + 25 * d, 100, 200)); }
static void npb_speed_act(int arg)
{
    (void)arg;
    int v = rb->global_settings->podcast_speed + 25;
    npb_speed_set(v > 200 ? 100 : v);
}

static const struct qs_btn np_chip_btns[NCHIPS] = {
    { "Shuffle", npb_shuffle_val, NULL, npb_shuffle_step, npb_shuffle_act, 0, 0 },
    { "Repeat", npb_repeat_val, NULL, npb_repeat_step, npb_repeat_act, 0, 0 },
    { "Speed", npb_speed_val, NULL, npb_speed_step, npb_speed_act, 0, 0 },
};

static void draw_np_chips(int x0, int y, int a)
{
    char buf[16];
    int n = np_nchips(), cw = 288 / n;
    rb->lcd_set_foreground(mix(C_BG, C_SEP, a));
    rb->lcd_hline(x0 + 16, x0 + 303, y);
    for (int i = 0; i < n; i++)
    {
        const struct qs_btn *b = &np_chip_btns[i];
        qs_cell(x0 + 16 + i * cw, y + 2, cw, b->cap, b->val(b->arg, buf, sizeof(buf)),
                -1, false, np_quick && i == np_chip, a);
    }
}

/* the queue, over Now Playing; its menu, as a level more: the rows go
   passive on the left, the header names the row the menu is for */
static void draw_queue(int x0, int py)
{
    char buf[24];
    fill(x0, py, LCD_WIDTH - x0, LCD_HEIGHT - py, C_BG);
    int m = ease(qm_p);
    int y = py + 6, hw = LCD_WIDTH - 2 * HOME_X;
    if (m < 256)
    {
        int a = 256 - m;
        text(x0 + HOME_X, y, q_book ? "Chapters" : "Up next", F_HEAD, mix(C_BG, C_FG, a));
        if (q_book)
            rb->snprintf(buf, sizeof(buf), "%d of %d",
                         book_live_at(&bcol, playing_id3()) + 1, bcol.count);
        else
            rb->snprintf(buf, sizeof(buf), "%d of %d",
                         rb->playlist_get_display_index(), q_amount);
        text(x0 + HOME_X, y + lead(F_HEAD), buf, F_SUB, mix(C_BG, C_MUTED, a));
    }
    if (m > 0 && qm_k < qcol.count)
    {
        const struct item *it = &qcol.items[qm_k];
        const char *nm = it->name ? it->name : "";
        text(x0 + HOME_X, y, fitted(nm, fit_len(nm, F_HEAD, hw)), F_HEAD, mix(C_BG, C_FG, m));
        if (it->sub)
            text(x0 + HOME_X, y + lead(F_HEAD), fitted(it->sub, fit_len(it->sub, F_SUB, hw)),
                 F_SUB, mix(C_BG, C_MUTED, m));
    }
    int top = y + lead(F_HEAD) + font_h[F_SUB] + 6;
    struct slotpos wide = { x0 + LIST_L, LIST_R - LIST_L, top, 150, 256, 256, 0 };
    if (!m)
    {
        draw_column(&qcol, &wide, &wide, 256, 256, 256, 0, 0);
        return;
    }
    /* both on the focus line, so the rows above the menu's show */
    struct slotpos pas = { x0 + PASSIVE_X, COL_W, top, FOCUS_Y, 256, 0, 256 };
    draw_column(&qcol, &wide, &pas, m, 256 - m, 256, 0, 0);
    struct slotpos act = { x0 + ACTIVE_X, COL_W, top, pas.focus, 256, 0, 0 };
    struct slotpos off = act;
    off.x = LCD_WIDTH + 8;
    draw_column(&qmcol, &off, &act, m, 256, 256, 0, 0);
}

static const struct settings_list *prow_setting(const struct prow *p);
/* Audio Effects is on the quick screen while there is playback */
static bool qs_fx_ok(void) { return rb->audio_status() & AUDIO_STATUS_PLAY; }
static int qs_cells(void) { return qs_page ? 4 : qs_fx_ok() ? 3 : 2; }

/* the settings of the quick screen's Audio Effects, cells 1 to 3 */
static const struct settings_list *qs_fx_set(int i)
{
    return prow_setting(&fx_rows[i == 1 ? 2 : i == 2 ? 3 : 4]);
}

/* ---------- the quick screens' buttons ---------- */
static void qs_eq(void);
static void qs_page_go(int page);
static void light_by(int dir);
static void setting_step(const struct settings_list *s, int dir, int notches);

static int qsb_light_gauge(int arg) { (void)arg; return light_pct() * 256 / 100; }
static void qsb_light_step(int arg, int d) { (void)arg; light_by(d); }

static const char *qsb_sleep_val(int arg, char *buf, size_t n)
{
    (void)arg;
    int left = rb->get_sleep_timer();
    if (left <= 0)
        return "Off";
    rb->snprintf(buf, n, "%d min", (left + 59) / 60);
    return buf;
}
static void qsb_sleep_set(int idx)
{
    sleep_idx = idx;
    rb->set_sleeptimer_duration(sleep_min[sleep_idx]);
}
static void qsb_sleep_step(int arg, int d)
{ (void)arg; qsb_sleep_set(clampi(sleep_idx + d, 0, (int)ARRAYLEN(sleep_min) - 1)); }
static void qsb_sleep_act(int arg)
{ (void)arg; qsb_sleep_set((sleep_idx + 1) % (int)ARRAYLEN(sleep_min)); }

static const char *qsb_fx_val(int arg, char *buf, size_t n)
{ (void)arg; (void)buf; (void)n; return "Effects"; }
static void qsb_fx_act(int arg) { (void)arg; qs_page_go(1); }

static const char *qsb_eq_val(int arg, char *buf, size_t n)
{ (void)arg; (void)buf; (void)n; return eq_name(); }
static void qsb_eq_act(int arg) { (void)arg; qs_eq(); }

static const char *qsb_set_val(int arg, char *buf, size_t n)
{
    const struct settings_list *s = qs_fx_set(arg);
    return rb->option_get_valuestring(s, buf, n, *(int *)s->setting);
}
static void qsb_set_step(int arg, int d)
{
    setting_step(qs_fx_set(arg), d < 0 ? -1 : 1, d < 0 ? -d : d);
    rb->settings_save();
}
static void qsb_set_act(int arg)
{
    rb->option_select_next_val(qs_fx_set(arg), false, true);
    rb->settings_save();
}

static const struct qs_btn qs_main_btns[] = {
    { "Light", NULL, qsb_light_gauge, qsb_light_step, NULL, 0, 0 },
    { "Sleep", qsb_sleep_val, NULL, qsb_sleep_step, qsb_sleep_act, 0, 0 },
    { "Audio", qsb_fx_val, NULL, NULL, qsb_fx_act, 0, 1 },
};
static const struct qs_btn qs_fx_btns[] = {
    { "Equalizer", qsb_eq_val, NULL, NULL, qsb_eq_act, 0, 1 },
    { "Bass Depth", qsb_set_val, NULL, qsb_set_step, qsb_set_act, 1, 0 },
    { "Ear Fatigue Reduction", qsb_set_val, NULL, qsb_set_step, qsb_set_act, 2, 0 },
    { "Volume Leveling", qsb_set_val, NULL, qsb_set_step, qsb_set_act, 3, 0 },
};

static const struct qs_btn *qs_btn_at(int i)
{ return qs_page ? &qs_fx_btns[i] : &qs_main_btns[i]; }

/* a cell: its caption, then its value or slider (fr >= 0), a chevron
   where it opens a screen */
static void qs_cell(int x, int y, int w, const char *cap, const char *val, int fr,
                    bool chev, bool on, int a)
{
    if (on)
        fill_r(x, y, w, QS_CELL_H, met->radius, mix(C_BG, C_SEL, a), 256);
    text(x + 6, y + 5, cap, F_CAP, mix(C_BG, on ? C_ONSEL : C_MUTED, a));
    if (fr >= 0)
    {
        w_slide(x + 6, y + 23, w - 12, fr, on, false, a);
        return;
    }
    unsigned c = mix(C_BG, on ? C_ONSEL : C_FG, a);
    text(x + 6, y + 21, val, F_LIST, c);
    if (chev)
        text_right(x + w - 8, y + 21, ">", F_LIST, c);
}

/* the quick screen, over everything: the page's buttons on a grid, up
   to two to a row on the effects page */
static void draw_qs(int y, int a)
{
    char buf[24];
    fill(0, y, LCD_WIDTH, LCD_HEIGHT - y, C_BG);
    rb->lcd_set_foreground(mix(C_BG, C_SEP, a));
    rb->lcd_hline(0, LCD_WIDTH - 1, y);
    int n = qs_cells(), cols = qs_page ? 2 : n, w = (LCD_WIDTH - 32) / cols;
    for (int i = 0; i < n; i++)
    {
        const struct qs_btn *b = qs_btn_at(i);
        const char *v = b->val ? b->val(b->arg, buf, sizeof(buf)) : NULL;
        qs_cell(16 + i % cols * w, y + 8 + i / cols * QS_CELL_H, w, b->cap, v,
                b->val ? -1 : b->gauge(b->arg), b->chev, i == qs_sel, a);
    }
}

/* ---------- drawing: home ---------- */
static bool title_morph;    /* this frame the selected label is the title's */

/* the menu, dx off its place; a staircase brings the rows in or takes them
   out to the left. With HOME_BELL, each label sits in by the bell of its
   distance from the selection. A label grows from the list's type to home's bold as the
   selection reaches it: between the two, both are drawn at one height. */
static void draw_home(int dx, int alpha, int st_ms, int st_step)
{
    int fl = font_h[F_LIST], fh = font_h[F_HOME];
    int y = home_top();
    for (int k = 0; k < hcol.count; k++)
    {
        int cov = row_cover(&hcol, k);
        int h = ROW_H + (HROW_SEL_H - ROW_H) * cov / 256;
        int sp = stagger_p(st_ms, st_step, k);
        int a = sp * alpha / 256;
        if (a && !(title_morph && k == hcol.sel))
        {
            const char *s = home_items[k].name;
            int x8 = (HOME_LX + dx) * 256 + home_indent(k * 256 - hcol.pos) - 40 * (256 - sp);
            int th8 = fl * 256 + (fh - fl) * cov;       /* the label's height */
            int y8 = y * 256 + (h * 256 - th8) / 2;
            /* at an opacity: closing Now Playing, the labels come back
               over its cover */
            if (cov == 0 || cov == 256)
                text_a((x8 + 128) >> 8, (y8 + 128) >> 8, s, cov ? F_HOME : F_LIST,
                       C_FG, a);
            else
                text_morph(s, F_LIST, F_HOME, x8, y8, cov, cov, C_FG, a);
        }
        y += h;
    }
}

static void fmt_count(char *buf, size_t n, int v, const char *noun)
{
    const char *pl = v == 1 ? "" : "s";
    if (v >= 1000)
        rb->snprintf(buf, n, "%d,%03d %s%s", v / 1000, v % 1000, noun, pl);
    else
        rb->snprintf(buf, n, "%d %s%s", v, noun, pl);
}

/* the podcast and book panels' text, centred under the cover: a line
   cut to w, and the title over up to n lines, the last one cut */
#define HP_META_GAP 4   /* the time left, set a little apart */
static int hp_line(int x, int y, int w, const char *s, int f, unsigned c, int a)
{
    const char *t = fitted(s, fit_len(s, f, w));
    text_a(x + (w - text_w(t, f)) / 2, y, t, f, c, a);
    return y + lead(f);
}

static int hp_title(int x, int y, int w, const char *s, int n, int a)
{
    char tmp[64];
    rb->strlcpy(tmp, s, sizeof(tmp));
    char *p = tmp;
    for (int k = 1; *p && k < n && text_w(p, F_LISTB) > w; k++)
    {
        int cut = -1;
        for (int i = 0; p[i]; i++)
        {
            if (p[i] != ' ')
                continue;
            p[i] = '\0';
            bool fits = text_w(p, F_LISTB) <= w;
            p[i] = ' ';
            if (!fits)
                break;
            cut = i;
        }
        if (cut < 0)
            break;      /* one long word: cut it here */
        p[cut] = '\0';
        y = hp_line(x, y, w, p, F_LISTB, C_FG, a);
        p += cut + 1;
    }
    return *p ? hp_line(x, y, w, p, F_LISTB, C_FG, a) : y;
}

/* the podcast heard last: its cover, its episode under way, and how many
   episodes are waiting overall. The panels' contents draw at their
   opacity over what is under them: two crossing in a move blend, where
   inks mixed towards the surface would stamp one over the other. */
static void draw_pod(int x0, int dy, int a)
{
    char buf[32];
    int x = x0 + 24, y = 20 + dy, s = 112, w = 112;
    int fade = 256;
    bool none;
    const fb_data *px = art_get(pod.key, 0, pod.path, AH_SHOW, true, &fade, &none);
    if (!px || fade < 256)
        fill_a(x, y, s, s, C_SEP, a);
    if (px)
        blit_cover(px, ART_S, pod.key, x * 256, y * 256, s * 256, s * 256, a * fade / 256);
    else if (none)
        draw_note(x, y, s, s, C_MUTED, a);
    y += s + 10;
    y = hp_title(x, y, w, pod.show, 2, a);
    if (pod.in_prog)
    {
        y = hp_line(x, y, w, pod.ep, F_SUB, C_FG, a) + HP_META_GAP;
        /* the one playing counts down */
        struct mp3entry *cur = playing_id3();
        int left = pod.left_min;
        if (cur && !rb->strcasecmp(db_rel(cur->path), db_rel(pod.path)))
            left = (int)((MAX(0, (long)cur->length - (long)cur->elapsed) + 59999) / 60000);
        rb->snprintf(buf, sizeof(buf), "%d min left", left);
        hp_line(x, y, w, buf, F_SUB, C_MUTED, a);
    }
    if (db_updating)
        rb->strlcpy(buf, "Updating library", sizeof(buf));
    else
        rb->snprintf(buf, sizeof(buf), "%d unplayed", pod.unread);
    if (pod.unread || db_updating)  /* centred in the panel, under the cover */
        text_a(x + (w - text_w(buf, F_CAP)) / 2, LCD_HEIGHT - 8 - font_h[F_CAP] + dy,
               buf, F_CAP, C_MUTED, a);
}

/* the book heard last: its cover, title, author and time left */
static void draw_book(int x0, int dy, int a)
{
    char buf[32], d[24];
    int x = x0 + 24, y = 20 + dy, s = 112, w = 112;
    if (bk.path[0])
    {
        int fade = 256;
        bool none;
        const fb_data *px = art_get(bk.key, 0, bk.path, AH_SHOW, true, &fade, &none);
        if (!px || fade < 256)
            fill_a(x, y, s, s, C_SEP, a);
        if (px)
            blit_cover(px, ART_S, bk.key, x * 256, y * 256, s * 256, s * 256, a * fade / 256);
        else if (none)
            draw_note(x, y, s, s, C_MUTED, a);
        y += s + 10;
        y = hp_title(x, y, w, bk.title, 3, a) + HP_META_GAP;
        /* the file playing counts down */
        struct mp3entry *cur = playing_id3();
        long left = bk.left_other + bk.left_file;
        if (cur && is_book_file(cur->path) && !rb->strcasecmp(db_rel(cur->path), db_rel(bk.path)))
            left = bk.left_other + MAX(0, (long)cur->length - (long)cur->elapsed);
        dur_str(d, sizeof(d), left);
        /* a stand-in was never started: its whole length, no countdown */
        if (left <= 0)
            rb->strlcpy(buf, "Finished", sizeof(buf));
        else
            rb->snprintf(buf, sizeof(buf), bk.heard ? "%s left" : "%s", d);
        hp_line(x, y, w, buf, F_SUB, C_MUTED, a);
    }
    if (db_updating)
        rb->strlcpy(buf, "Updating library", sizeof(buf));
    else
        fmt_count(buf, sizeof(buf), bk.count, "book");
    text_a(x + (w - text_w(buf, F_CAP)) / 2, LCD_HEIGHT - 8 - font_h[F_CAP] + dy,
           buf, F_CAP, C_MUTED, a);
}

/* ---------- home: the Music panel's artwork grid ----------
   Random albums' covers, bleeding off the panel's top, right and bottom,
   cut on its left edge; a colored tile stands in while a cover loads or
   when an album has none. Now and then one to three tiles flip like cards
   to another album: the starts of a series follow one another, never
   together, and a pause separates the series; the incoming face is asked
   of the loader during the pause, so no flip waits on the disk. */
#define HG_CELL     HGP_S
#define HG_GAP      2
#define HG_XREL     (-48)       /* a sliver of the first column shows */
#define HG_YREL     (-14)
#define HG_PITCH    (HG_CELL + HG_GAP)
#define HG_SPEED    7           /* the drift, px/s */
#define HG_FLIP_MS  420
#define HG_LAG_MS   190         /* from one start to the next, plus jitter */
#define HG_PERSP    48          /* the near edge swells by this /256 */

static const unsigned hg_pal[] = {
    LCD_RGBPACK(0x4a, 0x7a, 0xb8), LCD_RGBPACK(0xe2, 0xcf, 0x3a),
    LCD_RGBPACK(0xc2, 0x56, 0x9c), LCD_RGBPACK(0x55, 0xb0, 0x77),
    LCD_RGBPACK(0xaa, 0xb3, 0x4c), LCD_RGBPACK(0xdf, 0x7d, 0xe4),
    LCD_RGBPACK(0x5c, 0xc4, 0xbd), LCD_RGBPACK(0xd3, 0x94, 0x2c),
    LCD_RGBPACK(0x7a, 0x72, 0xd9), LCD_RGBPACK(0xd0, 0x54, 0x60),
};
#define HG_NCOL ((int)ARRAYLEN(hg_pal))

static unsigned char hg_tilec[HG_N];    /* each tile's fallback color */
static bool hg_seeded, hg_vis;
static struct { signed char cell, to_slot; unsigned char to; unsigned long t0; } hg_fl[3];
static int hg_nfl;
static signed char hg_in[3];    /* the next series' incoming faces */
static int hg_nin;
static long hg_due;                     /* the tick the next series is due */
static long hg_born;                    /* the seed's tick: the save's clock */
static long hg_save_due;
static long hg_bag_retry;
static long hg_sx;                      /* the drift, 1/256 px */
static unsigned long hg_t;              /* the drift's last advance */

/* a pool slot asked to load the bag's next album, -1 when neither has
   room; the color tile stays up until the cover lands. The bag's first
   album not already on the board is served; a small library may leave
   only repeats, and then a repeat beats a bare color. */
static int hg_request(void)
{
    int s = -1;
    for (int t = 0; t < HGP_SLOTS; t++)
        if (hgp_state[t] == HGP_FREE)
        {
            s = t;
            break;
        }
    if (s < 0 || hg_bag_used >= hg_bag_n)
        return -1;
    int32_t *bag = hg_bag[hg_bag_a];
    int pick = hg_bag_used;
    for (int i = hg_bag_used; i < hg_bag_n; i++)
    {
        bool dup = false;
        for (int t = 0; t < HGP_SLOTS; t++)
            dup |= hgp_state[t] != HGP_FREE && hgp_state[t] != HGP_NONE
                   && hgp_seek[t] == bag[i];
        if (!dup)
        {
            pick = i;
            break;
        }
    }
    int32_t seek = bag[pick];
    bag[pick] = bag[hg_bag_used];
    hg_bag_used++;
    hgp_seek[s] = seek;
    hgp_state[s] = HGP_WANT;
    art_poke();
    return s;
}

static void hg_seed(void)
{
    if (hg_seeded)
        return;
    hg_seeded = true;
    struct tm *tm = rb->get_time();
    rb->srand(*rb->current_tick
              ^ (tm ? (tm->tm_hour * 60 + tm->tm_min) * 60 + tm->tm_sec : 0));
    for (int i = 0; i < HG_N; i++)
    {
        int c = rb->rand() % HG_NCOL;
        /* not the tile to the left nor the one above */
        while ((i % HG_COLS && c == hg_tilec[i - 1])
               || (i >= HG_COLS && c == hg_tilec[i - HG_COLS]))
            c = rb->rand() % HG_NCOL;
        hg_tilec[i] = c;
    }
    rb->memset(hg_slot, -1, sizeof(hg_slot));
    /* the pool's states stay as they are: the loader may already have
       read the boot file's tiles into it while the UI was coming up */
    hg_bag_want = true;
    art_poke();
    hg_bag_retry = *rb->current_tick + HZ / 2;
    hg_due = *rb->current_tick + 2 * HZ;
    hg_born = *rb->current_tick;
    hg_save_due = hg_born + 45 * HZ;
    hg_t = NOW_US();
}

/* run the series' clock; true while a flip wants frames on the screen.
   visible: home is up, Music selected, the light on — off it, flips end
   on their own time and no new series starts. */
static bool hg_step(bool visible, bool *dirty)
{
    static unsigned seen;
    hg_vis = visible;
    hg_seed();      /* from the first pass: the grid fills while home
                       idles, not from the panel's first showing */
    unsigned long now = NOW_US();
    /* covers that landed since the last look */
    if (hgp_gen != seen)
    {
        seen = hgp_gen;
        if (visible)
            *dirty = true;
    }
    /* the bag resamples before it runs dry, so the walk works while the
       rest still serves — and briskly while it never filled, which is
       the database still coming up at boot */
    if (!hg_bag_want && hg_bag_n - hg_bag_used <= HG_BAG / 8
        && TIME_AFTER(*rb->current_tick, hg_bag_retry))
    {
        hg_bag_want = true;
        hg_bag_retry = *rb->current_tick + (hg_bag_n ? 5 * HZ : HZ / 2);
        art_poke();
    }
    /* cells without a cover ask for one: last session's tiles first,
       till the database wakes, then the bag; an album without art is
       dropped and the bag's next tried in its place */
    for (int k = 0; k < HG_N; k++)
    {
        if (hg_slot[k] >= 0 && hgp_state[(int)hg_slot[k]] == HGP_NONE)
        {
            hgp_state[(int)hg_slot[k]] = HGP_FREE;
            hg_slot[k] = -1;
        }
        if (hg_slot[k] == -1)
            hg_slot[k] = hg_boot_used < hg_boot_n ? hg_boot_used++
                                                  : hg_request();
    }
    /* a loaded slot no cell, series, or flip holds goes back to the
       pool: whatever lets one slip (the stamp race above all), it must
       not shrink the pool for good. The boot file's tiles still waiting
       for adoption are the one legitimate unheld kind. */
    static long hg_sweep_due;
    if (TIME_AFTER(*rb->current_tick, hg_sweep_due))
    {
        hg_sweep_due = *rb->current_tick + HZ;
        bool held[HGP_SLOTS] = {false};
        for (int k = 0; k < HG_N; k++)
            if (hg_slot[k] >= 0)
                held[(int)hg_slot[k]] = true;
        for (int i = 0; i < hg_nin; i++)
            if (hg_in[i] >= 0)
                held[hg_in[i]] = true;
        for (int i = 0; i < hg_nfl; i++)
            if (hg_fl[i].to_slot >= 0)
                held[(int)hg_fl[i].to_slot] = true;
        for (int s = 0; s < HGP_SLOTS; s++)
            if (!held[s] && !(s >= hg_boot_used && s < hg_boot_n)
                && (hgp_state[s] == HGP_OK || hgp_state[s] == HGP_NONE))
            {
                hgp_state[s] = HGP_FREE;
                hg_swept++;
            }
    }
    /* every so often the grid as it stands becomes the next boot's
       file; a much sparser grid than the file already holds is not
       worth a regression, so those passes are let by. So is the grid
       the file holds already: off screen it stands still, and saving
       it every 90 s all the same woke the drive each time (396 saves
       in one session on device). */
    if (!hg_save_want && TIME_AFTER(*rb->current_tick, hg_save_due))
    {
        static uint32_t saved_sig;
        int n = 0;
        uint32_t sig = 0;
        for (int k = 0; k < HG_N; k++)
            if (hg_slot[k] >= 0 && hgp_state[(int)hg_slot[k]] == HGP_OK)
            {
                n++;
                sig = sig * 31 + (uint32_t)hgp_seek[(int)hg_slot[k]] + k + 1;
            }
        if (n >= 12 && n + 4 >= hg_saved_n && sig != saved_sig)
        {
            saved_sig = sig;
            hg_save_want = true;
            art_poke();
        }
        hg_save_due = *rb->current_tick + 90 * HZ;
    }
    /* the grid drifts left; past a full pitch the columns shift, the one
       off the left edge comes back on the right with fresh colors */
    unsigned long dt = now - hg_t;
    hg_t = now;
    if (visible)
    {
        long last = hg_sx;
        hg_sx += (long)MIN(dt, 200000ul) * HG_SPEED * 256 / 1000000;
        if (hg_sx >= HG_PITCH * 256L)
        {
            hg_sx -= HG_PITCH * 256L;
            for (int r = 0; r < HG_ROWS; r++)
            {
                if (hg_slot[r * HG_COLS] >= 0)
                    hgp_state[(int)hg_slot[r * HG_COLS]] = HGP_FREE;
                for (int c = 0; c < HG_COLS - 1; c++)
                {
                    hg_tilec[r * HG_COLS + c] = hg_tilec[r * HG_COLS + c + 1];
                    hg_slot[r * HG_COLS + c] = hg_slot[r * HG_COLS + c + 1];
                }
            }
            for (int r = 0; r < HG_ROWS; r++)
            {
                int i = r * HG_COLS + HG_COLS - 1;
                int c = rb->rand() % HG_NCOL;
                while (c == hg_tilec[i - 1] || (r && c == hg_tilec[i - HG_COLS]))
                    c = rb->rand() % HG_NCOL;
                hg_tilec[i] = c;
                hg_slot[i] = -1;        /* a fresh album, asked for above */
            }
            /* a flip caught on the leaving column goes with it */
            for (int i = 0; i < hg_nfl; )
                if (hg_fl[i].cell % HG_COLS == 0)
                {
                    if (hg_fl[i].to_slot >= 0)
                        hgp_state[(int)hg_fl[i].to_slot] = HGP_FREE;
                    hg_fl[i] = hg_fl[--hg_nfl];
                }
                else
                    hg_fl[i++].cell--;
            if (!hg_nfl)
                hg_due = *rb->current_tick + (2 + rb->rand() % 4) * HZ;
        }
        if (hg_sx != last)
            *dirty = true;
    }
    for (int i = 0; i < hg_nfl; )
    {
        if ((long)(now - hg_fl[i].t0) >= HG_FLIP_MS * 1000L)
        {
            int c = hg_fl[i].cell;
            hg_tilec[c] = hg_fl[i].to;
            if (hg_slot[c] >= 0)
                hgp_state[(int)hg_slot[c]] = HGP_FREE;
            hg_slot[c] = hg_fl[i].to_slot >= 0 ? hg_fl[i].to_slot : -1;
            hg_fl[i] = hg_fl[--hg_nfl];
            if (!hg_nfl)        /* the series is over: a pause */
                hg_due = *rb->current_tick + (2 + rb->rand() % 4) * HZ;
        }
        else
            i++;
    }
    if (!visible)
        return false;
    if (!hg_nfl && TIME_AFTER(*rb->current_tick, hg_due))
    {
        if (!hg_nin)
        {
            /* the pause begins the next series' loads; the flips start
               once every incoming face is a cover in hand */
            int n = 1 + rb->rand() % 3;
            for (int i = 0; i < n; i++)
                hg_in[hg_nin++] = hg_request();
            hg_due = *rb->current_tick + HZ / 4;
            return hg_nfl > 0;
        }
        for (int i = 0; i < hg_nin; i++)
        {
            int in = hg_in[i];
            if (in >= 0 && hgp_state[in] == HGP_NONE)
            {
                /* no art: let it go, try the bag's next */
                hgp_state[in] = HGP_FREE;
                hg_in[i] = in = hg_request();
            }
            else if (in < 0)
                hg_in[i] = in = hg_request();
            if (in >= 0 && hgp_state[in] == HGP_WANT)
            {
                hg_due = *rb->current_tick + HZ / 4;
                return hg_nfl > 0;
            }
        }
        unsigned long t0 = now;
        int n = 0;
        for (int i = 0; i < hg_nin; i++)
        {
            int in = hg_in[i];
            if (in < 0 || hgp_state[in] != HGP_OK)
                continue;       /* the bag ran dry: a smaller series */
            int cell = -1;
            for (int tries = 0; tries < 2 * HG_N && cell < 0; tries++)
            {
                int c = rb->rand() % HG_N;
                bool dup = false;
                for (int j = 0; j < n; j++)
                    dup |= hg_fl[j].cell == c;
                if (!dup)
                    cell = c;
            }
            if (cell < 0)
            {
                hgp_state[in] = HGP_FREE;
                continue;
            }
            hg_fl[n].cell = cell;
            hg_fl[n].to_slot = in;
            hg_fl[n].to = (hg_tilec[cell] + 1 + rb->rand() % (HG_NCOL - 1))
                          % HG_NCOL;
            hg_fl[n].t0 = t0;
            t0 += (HG_LAG_MS + rb->rand() % 120) * 1000ul;
            n++;
        }
        hg_nfl = n;
        hg_nin = 0;
        if (!n)
            hg_due = *rb->current_tick + (2 + rb->rand() % 4) * HZ;
    }
    return hg_nfl > 0;
}

/* a flip on view wants the next frame too: the loop's second look at anim,
   past update(), would drop it and show only the flip's two ends */
static bool hg_moving(void)
{
    return hg_nfl > 0 && hg_vis;
}

/* one tile at fx8, 1/256 px; p 0..256 turns it: the width follows the
   cosine, front to the half, back after, and the edge coming near swells.
   xclip cuts what crosses the panel's left edge. A still tile blends its
   vertical edges by the subpixel part: the drift moves less than a pixel
   between frames, and whole-pixel steps would tick. */
static void hg_tile(long fx8, int y, unsigned col, int p, int a, int xclip)
{
    int x = (int)(fx8 >> 8), frac = (int)(fx8 & 255);
    if (p <= 0 || p >= 256)
    {
        int xl = frac ? x + 1 : x;      /* the first pixel fully covered */
        int w = HG_CELL - (frac != 0);
        if (frac && x >= xclip)
            fill_a(x, y, 1, HG_CELL, col, a * (256 - frac) / 256);
        w -= MAX(xclip - xl, 0);
        fill_a(MAX(xl, xclip), y, w, HG_CELL, col, a);
        if (frac && x + HG_CELL >= xclip)
            fill_a(x + HG_CELL, y, 1, HG_CELL, col, a * frac / 256);
        return;
    }
    x += frac >= 128;   /* the flip's own motion hides the pixel step */
    int deg = p * 180 / 256;
    long f = fp14_cos(deg), s = fp14_sin(deg);
    int wv = (int)(HG_CELL * (f < 0 ? -f : f) >> 14);
    if (wv < 2)
        return;
    int swell = (int)((HG_CELL * HG_PERSP >> 8) * s >> 14);
    int hl = HG_CELL + (f >= 0 ? swell : -swell);
    int hr = 2 * HG_CELL - hl;
    int cx = x + HG_CELL / 2, cy = y + HG_CELL / 2;
    for (int i = 0; i < wv; i++)
    {
        int px = cx - wv / 2 + i;
        if (px < xclip)
            continue;
        int hh = hl + (hr - hl) * i / (wv > 1 ? wv - 1 : 1);
        fill_a(px, cy - hh / 2, 1, hh, col, a);
    }
}

/* a cover tile at rest: scale_cover's edge coverage carries the drift's
   subpixel part, as fill_a does for the color tiles */
static void hg_tile_cover(const fb_data *src, long fx8, int y, int a, int xclip)
{
    int xl = MAX((int)(fx8 >> 8), xclip);
    int xr = MIN((int)((fx8 + HG_CELL * 256 + 255) >> 8), LCD_WIDTH);
    int yt = MAX(y, 0), yb = MIN(y + HG_CELL, LCD_HEIGHT);
    if (xl < xr && yt < yb)
        scale_cover(src, HGP_S, fb, fb_stride, xl, xr, yt, yb,
                    (int)fx8, y * 256, HG_CELL * 256, HG_CELL * 256, 65536, a);
}

/* a cover face mid-flip: the trapezoid's columns sample the tile nearest */
static void hg_flip_cover(const fb_data *src, long fx8, int y, int p, int a, int xclip)
{
    int x = (int)(fx8 >> 8) + ((fx8 & 255) >= 128);
    int deg = p * 180 / 256;
    long f = fp14_cos(deg), s = fp14_sin(deg);
    int wv = (int)(HG_CELL * (f < 0 ? -f : f) >> 14);
    if (wv < 2)
        return;
    int swell = (int)((HG_CELL * HG_PERSP >> 8) * s >> 14);
    int hl = HG_CELL + (f >= 0 ? swell : -swell);
    int hr = 2 * HG_CELL - hl;
    int cx = x + HG_CELL / 2, cy = y + HG_CELL / 2;
    unsigned a32 = a * 32 / 256;
    if (!a32)
        return;
    for (int i = 0; i < wv; i++)
    {
        int px = cx - wv / 2 + i;
        if (px < xclip || px >= LCD_WIDTH)
            continue;
        int hh = hl + (hr - hl) * i / (wv > 1 ? wv - 1 : 1);
        const fb_data *col = src + i * HG_CELL / wv;
        int top = cy - hh / 2;
        for (int r = 0; r < hh; r++)
            blend_at(px, top + r,
                     spread(col[MIN(r * HG_CELL / hh, HG_CELL - 1) * HG_CELL]), a32);
    }
}

static void draw_hgrid(int x0, int dy, int a)
{
    unsigned long now = NOW_US();
    for (int k = 0; k < HG_N; k++)
    {
        long fx8 = 256L * (x0 + HG_XREL + (k % HG_COLS) * HG_PITCH) - hg_sx;
        int y = HG_YREL + (k / HG_COLS) * HG_PITCH + dy;
        if ((int)(fx8 >> 8) + HG_CELL <= x0)
            continue;
        int p = 0;
        unsigned col = hg_pal[hg_tilec[k]];
        const fb_data *img = hg_slot[k] >= 0 && hgp_state[(int)hg_slot[k]] == HGP_OK
                             ? hgp_px + hg_slot[k] * HGP_PX : NULL;
        for (int i = 0; i < hg_nfl; i++)
            if (hg_fl[i].cell == k)
            {
                long us = (long)(now - hg_fl[i].t0);
                p = clampi(us / (HG_FLIP_MS * 1000L / 256), 0, 256);
                if (p >= 128)    /* the incoming face */
                {
                    col = hg_pal[hg_fl[i].to];
                    int in = hg_fl[i].to_slot;
                    img = in >= 0 && hgp_state[in] == HGP_OK
                          ? hgp_px + in * HGP_PX : NULL;
                }
                break;
            }
        if (img && (p <= 0 || p >= 256))
            hg_tile_cover(img, fx8, y, a, x0);
        else if (img)
            hg_flip_cover(img, fx8, y, p, a, x0);
        else
            hg_tile(fx8, y, col, p, a, x0);
    }
}

/* a panel with nothing to show, once a walk or the boot file says so:
   its illustration at a quarter strength, then where the files go, all
   centred on the panel; lines are placed by their middles, from the
   illustration's top as in the mock-up */
static void draw_empty_help(int x0, int dy, int a, const unsigned char *art,
                            const char *title, const char *how,
                            const char *folder)
{
    int cx = x0 + (LCD_WIDTH - HPANEL_X) / 2, y = 26 + dy;
    paint_mask(cx - ART_PANEL_W / 2, y, ART_PANEL_W, ART_PANEL_H, art,
               C_FG, a / 4);
    /* a scan may yet find some: say so rather than how to add them */
    char seen[24];
    if (db_updating)
    {
        title = "Updating Library";
        rb->snprintf(seen, sizeof(seen), "%d files checked", db_checked);
        how = seen;
        folder = NULL;
    }
    text_a(cx - text_w(title, F_LISTB) / 2, y + 120 - font_h[F_LISTB] / 2,
           title, F_LISTB, C_MUTED, a);
    text_a(cx - text_w(how, F_SUB) / 2, y + 161 - font_h[F_SUB] / 2,
           how, F_SUB, C_MUTED, a);
    if (!folder)
        return;
    /* the folder's mark, a gap, its name: the pair centred */
    int fw = text_w(folder, F_SUB), gap = 4;
    int fx = cx - (ART_FOLDER_W + gap + fw) / 2, my = y + 179;
    paint_mask(fx, my - ART_FOLDER_H / 2, ART_FOLDER_W, ART_FOLDER_H,
               art_folder, C_MUTED, a);
    text_a(fx + ART_FOLDER_W + gap, my - font_h[F_SUB] / 2, folder, F_SUB,
           C_MUTED, a);
}

/* what entry e shows on the panel; Now Playing's cover is a node of its own */
static void draw_hcontent(int e, int x0, int dy, int a)
{
    char buf[32];
    int y = 54 + dy;
    switch (e)
    {
        case H_MUSIC:
            draw_hgrid(x0, dy, a);
            break;
        case H_PODCASTS:
            if (pod.any)
                draw_pod(x0, dy, a);
            else if (pod_known)
                draw_empty_help(x0, dy, a, art_podcasts, "No Podcasts",
                                "Copy shows to", "Podcasts");
            break;
        case H_BOOKS:
            if (bk.count)
                draw_book(x0, dy, a);
            else if (bk_known)
                draw_empty_help(x0, dy, a, art_audiobooks, "No Audiobooks",
                                "Copy books to", "Audiobooks");
            break;
        case H_PLAYLISTS:
            if (!n_playlists)
                break;
            fmt_count(buf, sizeof(buf), n_playlists, "playlist");
            text_a(x0 + (LCD_WIDTH - HPANEL_X - text_w(buf, F_LISTB)) / 2, y, buf,
                   F_LISTB, C_MUTED, a);
            break;
        default:
            break;      /* Settings: nothing to show */
    }
}

/* the panel, dx off its place, rounded on its left side; each entry's
   content slides a short way and fades with its row's distance from the
   selection, so the wheel moves it the way it moves the menu */
static void draw_hpanel(int dx, int alpha)
{
    static const unsigned char round[4] = { 2, 1, 0, 0 };
    int x0 = HPANEL_X + dx;
    if (x0 >= LCD_WIDTH || alpha <= 0)
        return;
    unsigned bg = mix(C_BG, C_SURFACE, alpha);
    fill(x0 + 4, 0, LCD_WIDTH - x0 - 4, LCD_HEIGHT, bg);
    fill(x0, 4, 4, LCD_HEIGHT - 8, bg);
    for (int r = 0; r < 4; r++)
    {
        fill(x0 + round[r], r, 4 - round[r], 1, bg);
        fill(x0 + round[r], LCD_HEIGHT - 1 - r, 4 - round[r], 1, bg);
    }
    for (int k = 0; k < hcol.count; k++)
    {
        int d = k * 256 - hcol.pos;
        if (d <= -256 || d >= 256)
            continue;
        draw_hcontent(home_ent[k], x0, HP_SLIDE * d / 256,
                      alpha * (256 - (d < 0 ? -d : d)) / 256);
    }
}

/* ---------- Time & Date ---------- */
/* One input in focus at the middle, the next peeking below; SELECT confirms
   it and the inputs slide up to the next, PREV / NEXT move between them
   without confirming, MENU leaves and keeps what is set. The title and the
   line under it read what was confirmed. */
enum { CI_FMT, CI_HOUR, CI_MIN, CI_MON, CI_DAY, CI_YEAR, CI_N };
#define CLK_ROW(i)      MIN(i, 3)       /* the date's three fields share a row */
#define CLK_STEP        123             /* from an input's place to the next's */
#define CLK_CX          160
#define DIAL_TOP        92              /* a dial in focus; peeking: 215 */
#define DIAL_R          48
#define T_CLK_SLIDE     320
#define T_CLK_STEP      140
#define T_CLK_FADE      220

static int clk_in;
static int clk_v[CI_N], clk_ok[CI_N];  /* the values, and those confirmed */
static int clk_hacc, clk_macc;          /* the dials' turns, unwrapped */
static struct tm clk_tm0;               /* the clock as it was opened */
static struct tween tw_row, tw_hour, tw_min, tw_seg, tw_field;
static int clk_fade = -1;               /* the numeral fading up, confirmed */
static unsigned long clk_fade_t0;

static const char *const clk_mon[12] = {
    "jan.", "feb.", "mar.", "apr.", "may", "june",
    "july", "aug.", "sept.", "oct.", "nov.", "dec.",
};

static bool play_long, sel_long, menu_long, ep_press;

static int imod(int v, int m) { v %= m; return v < 0 ? v + m : v; }

static int clk_days(int mon, int year)
{
    static const signed char d[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return d[mon] + (mon == 1 && leap);
}

static bool clk_moving(void)
{
    unsigned long now = NOW_US();
    return view == V_CLOCK && (tw_moving(&tw_row, now) || tw_moving(&tw_hour, now)
                        || tw_moving(&tw_min, now) || tw_moving(&tw_seg, now)
                        || tw_moving(&tw_field, now)
                        || (clk_fade >= 0 && now - clk_fade_t0 < T_CLK_FADE * 1000ul));
}

static void clk_enter(void)
{
    scene_capture();        /* the transition leaves what is on screen */
    struct tm *tm = rb->get_time();
    clk_tm0 = *tm;
    clk_v[CI_FMT] = rb->global_settings->timeformat ? 1 : 0;
    clk_v[CI_HOUR] = clk_hacc = tm->tm_hour;
    clk_v[CI_MIN] = clk_macc = tm->tm_min;
    clk_v[CI_MON] = clampi(tm->tm_mon, 0, 11);
    clk_v[CI_YEAR] = clampi(tm->tm_year + 1900, 2000, 2099);
    clk_v[CI_DAY] = clampi(tm->tm_mday, 1, clk_days(clk_v[CI_MON], clk_v[CI_YEAR]));
    rb->memcpy(clk_ok, clk_v, sizeof(clk_ok));
    clk_in = CI_FMT;
    clk_fade = -1;
    tw_set(&tw_row, 0);
    tw_set(&tw_hour, clk_hacc * 256);
    tw_set(&tw_min, clk_macc * 256);
    tw_set(&tw_seg, clk_v[CI_FMT] * 256);
    tw_set(&tw_field, 0);
    view = V_CLOCK;
    go(TK_VIEW_OPEN, "clock open");
}

static void clk_close(void)
{
    scene_capture();
    struct tm tm = clk_tm0;
    tm.tm_hour = clk_v[CI_HOUR];
    tm.tm_min = clk_v[CI_MIN];
    tm.tm_mon = clk_v[CI_MON];
    tm.tm_mday = clk_v[CI_DAY];
    tm.tm_year = clk_v[CI_YEAR] - 1900;
    /* untouched, the clock keeps its seconds */
    if (tm.tm_hour != clk_tm0.tm_hour || tm.tm_min != clk_tm0.tm_min
        || tm.tm_mon != clk_tm0.tm_mon || tm.tm_mday != clk_tm0.tm_mday
        || tm.tm_year != clk_tm0.tm_year)
    {
        tm.tm_sec = 0;
        set_day_of_week(&tm);
        set_time(&tm);
    }
    if (rb->global_settings->timeformat != clk_v[CI_FMT])
    {
        rb->global_settings->timeformat = clk_v[CI_FMT];
        rb->settings_save();
    }
    view = V_NONE;
    go(TK_VIEW_CLOSE, "clock close");
}

static void clk_focus(int i)
{
    unsigned long now = NOW_US();
    if (CLK_ROW(i) == 3)
    {
        if (CLK_ROW(clk_in) == 3)
            tw_go(&tw_field, (i - CI_MON) * 256, now, T_CLK_STEP);
        else
            tw_set(&tw_field, (i - CI_MON) * 256);
    }
    if (CLK_ROW(i) != CLK_ROW(clk_in))
        tw_go(&tw_row, CLK_ROW(i) * 256, now, T_CLK_SLIDE);
    if (i == clk_fade)
        clk_fade = -1;
    clk_in = i;
}

static void clk_turn(int dir)
{
    unsigned long now = NOW_US();
    int *v = clk_v;
    switch (clk_in)
    {
        case CI_FMT:
            v[CI_FMT] = dir > 0;
            tw_go(&tw_seg, v[CI_FMT] * 256, now, T_CLK_STEP);
            break;
        case CI_HOUR:
            clk_hacc += dir;
            v[CI_HOUR] = imod(clk_hacc, 24);
            tw_go(&tw_hour, clk_hacc * 256, now, T_CLK_STEP);
            break;
        case CI_MIN:
            clk_macc += dir;
            v[CI_MIN] = imod(clk_macc, 60);
            tw_go(&tw_min, clk_macc * 256, now, T_CLK_STEP);
            break;
        case CI_MON:
            v[CI_MON] = imod(v[CI_MON] + dir, 12);
            break;
        case CI_DAY:
            v[CI_DAY] = 1 + imod(v[CI_DAY] - 1 + dir, clk_days(v[CI_MON], v[CI_YEAR]));
            break;
        default:
            v[CI_YEAR] = 2000 + imod(v[CI_YEAR] - 2000 + dir, 100);
            break;
    }
    v[CI_DAY] = MIN(v[CI_DAY], clk_days(v[CI_MON], v[CI_YEAR]));
}

/* the wheel, SELECT, PREV / NEXT and a short MENU are the screen's */
static bool clk_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rep = b & BUTTON_REPEAT, rel = b & BUTTON_REL;
    switch (base)
    {
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
            if (!rel)
                clk_turn(base == BUTTON_SCROLL_FWD ? 1 : -1);
            return true;
        case BUTTON_SELECT:
            if (rel || rep)
                return true;
            clk_ok[clk_in] = clk_v[clk_in];
            if (clk_in >= CI_MON)       /* a day can follow its month */
                rb->memcpy(&clk_ok[CI_MON], &clk_v[CI_MON], 3 * sizeof(int));
            if (clk_in == CI_HOUR || clk_in == CI_MIN)
            {
                clk_fade = clk_in;
                clk_fade_t0 = NOW_US();
            }
            if (clk_in == CI_YEAR)
                clk_close();
            else
                clk_focus(clk_in + 1);
            return true;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            if (!rel)
                clk_focus(imod(clk_in + (base == BUTTON_RIGHT ? 1 : -1), CI_N));
            return true;
        case BUTTON_MENU:
            if (!rel || menu_long)
                return false;       /* held: the quick screen */
            clk_close();
            return true;
    }
    return false;
}

/* a ray of the dial at deg, from r0 to r1 (1/64 px) */
static void dial_ray(int cx, int cy, int deg, int r0, int r1, int hw, unsigned c, int alpha)
{
    long s = fp14_sin(deg), k = fp14_cos(deg);
    capsule(cx * 64 + (int)(s * r0 >> 14), cy * 64 - (int)(k * r0 >> 14),
            cx * 64 + (int)(s * r1 >> 14), cy * 64 - (int)(k * r1 >> 14), hw, c, alpha);
}

/* twelve ticks; the hour dial's swell around pos (1/256 of a tick), the
   minute dial's stay still over a bar that turns with the value */
static void draw_dial(int cx, int cy, bool hours, int pos, unsigned c, int act, int alpha)
{
    if (!hours)
    {
        int deg = (int)((long)pos * 6 / 256);
        dial_ray(cx, cy, imod(deg, 360), 31 * 64 + 38, 54 * 64 + 26, 154,
                 c, alpha * lerp(128, 192, act) / 256);
    }
    for (int k = 0; k < 12; k++)
    {
        int s = 0;
        if (hours)
        {
            /* the distance to the value, in 1/256 of a tick, around */
            int d = imod(k * 256 - pos, 12 * 256);
            d = MIN(d, 12 * 256 - d);
            /* (1 - d^2 / 2.35)^2: a third at the next tick, none at 1.5 */
            int q = 256 - (int)((long)d * d / 256 * 256 / 602);
            s = q > 0 ? q * q / 256 : 0;
        }
        dial_ray(cx, cy, k * 30, lerp(37 * 64 + 38, 34 * 64, s),
                 lerp(47 * 64 + 38, 56 * 64 + 38, s), lerp(64, 160, s), c, alpha);
    }
}

/* the numeral in a dial; one confirmed fades up out of it */
static void dial_num(int cx, int cy, int which, const char *s, const char *sub, int alpha)
{
    int y = cy + 3 - font_h[F_TITLE] / 2;
    if (clk_fade == which)
    {
        int p = clampi((int)((NOW_US() - clk_fade_t0) / 1000) * 256 / T_CLK_FADE, 0, 256);
        alpha = alpha * (256 - p) / 256;
        y -= 14 * ease(p) / 256;
    }
    if (alpha <= 0)
        return;
    if (sub)
        y -= 6;
    text(cx - text_w(s, F_TITLE) / 2, y, s, F_TITLE, mix(C_BG, C_FG, alpha));
    if (sub)
        text(cx - text_w(sub, F_CAP) / 2, y + font_h[F_TITLE] - 8, sub, F_CAP,
             mix(C_BG, C_MUTED, alpha));
}

/* the place of an input r rows from the one in focus (1/256), its alpha */
static int clk_y(int r, int at, int peek, int *alpha)
{
    if (r < 0)
    {
        *alpha = clampi(256 + 2 * r, 0, 256);
        return at + CLK_STEP * r / 256;
    }
    *alpha = clampi(768 - 2 * r, 0, 256);   /* whole while it peeks */
    if (r <= 256)
        return lerp(at, peek, r);
    return peek + CLK_STEP * (r - 256) / 256;
}

static void draw_clock(int dx, int alpha)
{
    char t[24], d[24];
    unsigned long now = NOW_US();
    int h = clk_ok[CI_HOUR];
    if (clk_ok[CI_FMT])
        rb->snprintf(t, sizeof(t), "%d:%02d %s", (h + 11) % 12 + 1, clk_ok[CI_MIN],
                     h < 12 ? "AM" : "PM");
    else
        rb->snprintf(t, sizeof(t), "%02d:%02d", h, clk_ok[CI_MIN]);
    rb->snprintf(d, sizeof(d), "%s %d, %d", clk_mon[clk_ok[CI_MON]], clk_ok[CI_DAY],
                 clk_ok[CI_YEAR]);
    text_a(HOME_X + dx, TITLE_Y, t, F_TITLE, C_FG, alpha);
    text_a(HOME_X + dx, HDR_Y, d, F_SUB, C_MUTED, alpha);

    int row = tw_at(&tw_row, now);
    for (int i = 0; i < 4; i++)
    {
        int r = i * 256 - row, a;
        if (r <= -256 || r >= 512)
            continue;
        int act = 256 - clampi(r < 0 ? -r : r, 0, 256);
        unsigned ink = mix(C_MUTED, C_ACCENT, act);
        unsigned line = mix(C_MUTED, C_LINE, act);  /* the dials' thin strokes */
        if (i == 0)
        {
            /* 24h | AM/PM: the choice's box slides between the halves */
            int y = clk_y(r, 135, 215, &a);
            a = a * alpha / 256;
            static const char *const lab[2] = { "24h", "AM/PM" };
            w_seg(HOME_X + dx, y, LCD_WIDTH - 2 * HOME_X, lab, 2, tw_at(&tw_seg, now),
                  clk_v[CI_FMT], act, a);
        }
        else if (i < 3)
        {
            int y = clk_y(r, DIAL_TOP, 215, &a);
            a = a * alpha / 256;
            int cy = y + DIAL_R;
            bool hours = i == 1;
            draw_dial(CLK_CX + dx, cy, hours, tw_at(hours ? &tw_hour : &tw_min, now),
                      mix(C_BG, line, a), act, 256);
            int na = act * a / 256;
            char s[4];
            if (hours && clk_v[CI_FMT])
            {
                rb->snprintf(s, sizeof(s), "%d", (clk_v[CI_HOUR] + 11) % 12 + 1);
                dial_num(CLK_CX + dx, cy, CI_HOUR, s, clk_v[CI_HOUR] < 12 ? "AM" : "PM", na);
            }
            else
            {
                rb->snprintf(s, sizeof(s), "%02d", hours ? clk_v[CI_HOUR] : clk_v[CI_MIN]);
                dial_num(CLK_CX + dx, cy, i, s, NULL, na);
            }
        }
        else
        {
            /* month, day, year: the field in focus in the accent, between
               two chevrons */
            int y = clk_y(r, 125, 218, &a);
            a = a * alpha / 256;
            char f[3][8];
            rb->strlcpy(f[0], clk_mon[clk_v[CI_MON]], sizeof(f[0]));
            rb->snprintf(f[1], sizeof(f[1]), "%d", clk_v[CI_DAY]);
            rb->snprintf(f[2], sizeof(f[2]), "%d", clk_v[CI_YEAR]);
            static const char *const gap[3] = { "  ", ",  ", "" };
            int fw[3], cx[3], tw = 0;
            for (int k = 0; k < 3; k++)
            {
                fw[k] = text_w(f[k], F_TITLE);
                tw += fw[k] + text_w(gap[k], F_TITLE);
            }
            int x = CLK_CX + dx - tw / 2;
            int foc = CLK_ROW(clk_in) == 3 ? clk_in - CI_MON : -1;
            unsigned rest = mix(C_MUTED, mix(C_BG, C_FG, 192), act);
            for (int k = 0; k < 3; k++)
            {
                cx[k] = x + fw[k] / 2;
                if (k == foc && C_LINE != C_ACCENT)
                {
                    /* an accent too pale to be ink: the field on it */
                    fill_r(x - 6, y + 2, fw[k] + 12, font_h[F_TITLE] - 2, met->radius,
                           C_ACCENT, a * act / 256);
                    text(x, y, f[k], F_TITLE, mix(C_BG, mix(rest, C_ONSEL, act), a));
                }
                else
                    text(x, y, f[k], F_TITLE, mix(C_BG, k == foc ? ink : rest, a));
                x += fw[k];
                text(x, y, gap[k], F_TITLE, mix(C_BG, rest, a));
                x += text_w(gap[k], F_TITLE);
            }
            if (foc >= 0 && act)
            {
                int fp = tw_at(&tw_field, now), k0 = clampi(fp >> 8, 0, 2);
                int k1 = MIN(k0 + 1, 2), chx = lerp(cx[k0], cx[k1], fp & 255);
                unsigned ch = mix(C_BG, C_MUTED, a * act / 256);
                int ty = y + 2 + font_h[F_TITLE] / 2;
                for (int j = 0; j < 7; j++)
                {
                    fill(chx - j, ty - 38 + j, 2 * j + 1, 1, ch);
                    fill(chx - j, ty + 37 - j, 2 * j + 1, 1, ch);
                }
            }
        }
    }
}

/* ---------- Storage ---------- */
/* the disk by kind, as the original firmware showed it: the audio under
   /Podcasts, under /Audiobooks and anywhere else, walked a few ms a frame
   as the view opens (the dircache makes it quick); Other is the rest of
   what is used */
enum { SK_MUSIC, SK_PODCASTS, SK_BOOKS, SK_OTHER, SK_N };
static const char *const sk_name[SK_N] = { "Music", "Podcasts", "Audiobooks", "Other" };
#define STOR_DEPTH      8       /* deeper folders are left to Other */
#define T_STOR_FADE     300

static struct {
    unsigned long size_kib, free_kib;
    unsigned long kib[SK_N];            /* as shown; other: the rest */
    bool known;                         /* a walk has ended */
    unsigned long known_t0;             /* when, the kinds fade in */
    /* the walk */
    int depth;                          /* -1: not walking */
    DIR *d[STOR_DEPTH];
    short plen[STOR_DEPTH];
    signed char kind[STOR_DEPTH];       /* the kind a folder's audio is */
    unsigned long long bytes[SK_OTHER];
    char path[MAX_PATH];
} stor = { .depth = -1 };

static void stor_stop(void)
{
    for (; stor.depth >= 0; stor.depth--)
        rb->closedir(stor.d[stor.depth]);
}

static void stor_done(void)
{
    unsigned long sum = 0, used = stor.size_kib - MIN(stor.free_kib, stor.size_kib);
    for (int k = 0; k < SK_OTHER; k++)
    {
        stor.kib[k] = (unsigned long)(stor.bytes[k] >> 10);
        sum += stor.kib[k];
    }
    stor.kib[SK_OTHER] = used > sum ? used - sum : 0;
    if (!stor.known)
        stor.known_t0 = NOW_US();
    stor.known = true;
}

/* the walk, for budget_us at most */
static void stor_step(unsigned long budget_us)
{
    unsigned long t0 = NOW_US();
    while (stor.depth >= 0 && NOW_US() - t0 < budget_us)
    {
        int dp = stor.depth;
        struct dirent *e = rb->readdir(stor.d[dp]);
        if (!e)
        {
            rb->closedir(stor.d[dp]);
            if (--stor.depth >= 0)
                stor.path[stor.plen[stor.depth]] = '\0';
            else
                stor_done();
            continue;
        }
        const char *name = e->d_name;
        if (name[0] == '.' && (!name[1] || (name[1] == '.' && !name[2])))
            continue;
        struct dirinfo info = rb->dir_get_info(stor.d[dp], e);
        if (!(info.attribute & ATTR_DIRECTORY))
        {
            if ((rb->filetype_get_attr(name) & FILE_ATTR_MASK) == FILE_ATTR_AUDIO)
                stor.bytes[stor.kind[dp]] += info.size;
            continue;
        }
        size_t n = stor.plen[dp], l = rb->strlen(name);
        if (dp + 1 >= STOR_DEPTH || n + l + 2 > sizeof(stor.path))
            continue;
        char *p = stor.path + n;
        if (n > 1)
            *p++ = '/';
        rb->memcpy(p, name, l + 1);
        DIR *d = rb->opendir(stor.path);
        if (!d)
        {
            stor.path[n] = '\0';
            continue;
        }
        stor.d[dp + 1] = d;
        stor.plen[dp + 1] = p + l - stor.path;
        stor.kind[dp + 1] = dp ? stor.kind[dp]
                          : !rb->strcasecmp(name, "podcasts") ? SK_PODCASTS
                          : !rb->strcasecmp(name, "audiobooks") ? SK_BOOKS : SK_MUSIC;
        stor.depth++;
    }
}

static bool stor_busy(void)
{
    return view == V_STORAGE
           && (stor.depth >= 0
               || (stor.known && NOW_US() - stor.known_t0 < T_STOR_FADE * 1000ul));
}

static void stor_enter(void)
{
    scene_capture();
    sector_t size, free;
    volume_size(IF_MV(0,) &size, &free);
    stor.size_kib = size;
    stor.free_kib = free;
    /* walked again each time, what was known stays up meanwhile */
    stor_stop();
    rb->memset(stor.bytes, 0, sizeof(stor.bytes));
    rb->strcpy(stor.path, "/");
    stor.plen[0] = 1;
    stor.kind[0] = SK_MUSIC;
    stor.d[0] = rb->opendir("/");
    stor.depth = stor.d[0] ? 0 : -1;
    view = V_STORAGE;
    go(TK_VIEW_OPEN, "storage open");
}

static void stor_close(void)
{
    scene_capture();
    stor_stop();
    view = V_NONE;
    go(TK_VIEW_CLOSE, "storage close");
}

/* nothing to set: a short MENU leaves, the rest is held off the list */
static bool stor_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    switch (base)
    {
        case BUTTON_MENU:
            if (!(b & BUTTON_REL) || menu_long)
                return false;       /* held: the quick screen */
            stor_close();
            return true;
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
        case BUTTON_SELECT:
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            return true;
    }
    return false;
}

/* the kinds' colours: Plat has hues of its own, two clear of the accent,
   the colorways their roles */
static void stor_colors(unsigned c[SK_N])
{
    c[SK_MUSIC] = C_ACCENT;
    c[SK_OTHER] = mix(C_BG, C_MUTED, 154);
    if (rb->global_settings->shell_theme != TH_PLAT)
    {
        c[SK_PODCASTS] = C_FG;
        c[SK_BOOKS] = C_MUTED;
        return;
    }
    /* violet, orange, teal, pink; the accents each is too near */
    static const struct { unsigned light, dark; unsigned char near; } hue[] = {
        { LCD_RGBPACK(0x8e, 0x44, 0xd6), LCD_RGBPACK(0xa0, 0x66, 0xe8), 1 << 1 },
        { LCD_RGBPACK(0xe8, 0x86, 0x2a), LCD_RGBPACK(0xf0, 0x95, 0x3a), 1 << 3 | 1 << 4 },
        { LCD_RGBPACK(0x1a, 0x9e, 0x8f), LCD_RGBPACK(0x2b, 0xb3, 0xa3), 1 << 5 | 1 << 6 },
        { LCD_RGBPACK(0xe0, 0x45, 0x7b), LCD_RGBPACK(0xec, 0x5f, 0x90), 1 << 2 | 1 << 3 },
    };
    int acc = rb->global_settings->shell_accent, k = SK_PODCASTS;
    for (unsigned i = 0; i < ARRAYLEN(hue) && k <= SK_BOOKS; i++)
        if (!(hue[i].near & (1 << acc)))
            c[k++] = pal.dark ? hue[i].dark : hue[i].light;
}

static void draw_storage(int dx, int alpha)
{
    /* the bar's place, height, gap, least width, by theme */
    static const struct { short y, h, gap, minw; } bars[3] = {
        { 96, 12, 2, 6 }, { 100, 14, 2, 6 }, { 90, 12, 3, 12 },
    };
    int th = clampi(rb->global_settings->shell_theme, 0, 2);
    int by = bars[th].y, bh = bars[th].h, gap = bars[th].gap;
    int rad = met->radius ? bh / 2 : 0;
    char a[16], b[16], s[48];

    text_a(HOME_X + dx, TITLE_Y, "Storage", F_TITLE, C_FG, alpha);
    fmt_size(a, sizeof(a), stor.free_kib);
    fmt_size(b, sizeof(b), stor.size_kib);
    rb->snprintf(s, sizeof(s), "%s free of %s", a, b);
    text_a(HOME_X + dx, HDR_Y, s, F_SUB, C_MUTED, alpha);

    unsigned col[SK_N];
    stor_colors(col);
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    unsigned long total = MAX(stor.size_kib, 1);
    unsigned free_c = mix(C_BG, C_FG, 23);
    /* until the walk ends, what is used in one piece */
    int used_w = (int)((unsigned long long)W * (total - MIN(stor.free_kib, total)) / total);
    int fa = !stor.known ? 0
           : clampi((int)((NOW_US() - stor.known_t0) / 1000) * 256 / T_STOR_FADE, 0, 256);
    if (fa < 256)
    {
        fill_r(x0, by, used_w - gap, bh, rad, col[SK_OTHER], alpha);
        fill_r(x0 + used_w, by, W - used_w, bh, rad, free_c, alpha);
    }
    if (!stor.known)
        return;

    /* the kinds there are, none narrower than its least width */
    int w[SK_N], x = x0, sum = 0, big = SK_MUSIC;
    for (int k = 0; k < SK_N; k++)
    {
        w[k] = !stor.kib[k] ? 0
             : MAX(bars[th].minw + gap, (int)((unsigned long long)W * stor.kib[k] / total));
        sum += w[k];
        if (w[k] > w[big])
            big = k;
    }
    /* the free space keeps its share, the biggest kind gives way */
    int room = W - (int)((unsigned long long)W * MIN(stor.free_kib, total) / total);
    if (sum > room)
        w[big] -= sum - room;
    int ka = alpha * fa / 256;
    for (int k = 0; k < SK_N; k++)
        if (w[k])
        {
            fill_r(x, by, w[k] - gap, bh, rad, col[k], ka);
            x += w[k];
        }
    if (x0 + W - x > gap)
        fill_r(x, by, x0 + W - x, bh, rad, free_c, ka);

    /* the legend, a row a kind there is */
    int y = by + bh + 16;
    for (int k = 0; k < SK_N; k++)
    {
        if (!stor.kib[k] && k != SK_OTHER)
            continue;
        fill_r(x0, y + 8, 10, 10, met->radius ? 5 : 0, col[k], ka);
        text(x0 + 18, y + 2, sk_name[k], F_LIST, mix(C_BG, C_FG, ka));
        fmt_size(a, sizeof(a), stor.kib[k]);
        text_right(x0 + W, y + 4, a, F_SUB, mix(C_BG, C_MUTED, ka));
        y += 26;
    }
}

/* ---------- Track Info, Album Info ---------- */
/* what a context menu tells of a track or an album: its tags and its
   file, a row each, the value right; the wheel scrolls them */
#define INFO_MAX    12
#define INFO_ROW    26
static struct {
    const char *title;
    char name[96];
    int n, top;
    struct { const char *lab; char val[48]; } r[INFO_MAX];
} info;
static struct mp3entry info_id3;
static void tick(void);

static void info_row(const char *lab, const char *val)
{
    if (!val || !val[0] || info.n >= INFO_MAX)
        return;
    info.r[info.n].lab = lab;
    rb->strlcpy(info.r[info.n].val, val, sizeof(info.r[0].val));
    info.n++;
}

static void fmt_length(char *buf, size_t n, unsigned long ms)
{
    unsigned long s = ms / 1000;
    if (s >= 3600)
        rb->snprintf(buf, n, "%lu:%02lu:%02lu", s / 3600, s / 60 % 60, s % 60);
    else
        rb->snprintf(buf, n, "%lu:%02lu", s / 60, s % 60);
}

/* a file's tags, the one playing's as playback has it, any other's read
   from the file */
static struct mp3entry *info_id3_of(const char *file)
{
    struct mp3entry *id3 = playing_id3();
    if (id3 && !rb->strcmp(db_rel(id3->path), db_rel(file)))
        return id3;
    id3 = &info_id3;
    rb->memset(id3, 0, sizeof(*id3));
    int fd = rb->open(file, O_RDONLY);
    if (fd >= 0)
    {
        rb->get_metadata(id3, fd, file);
        rb->close(fd);
    }
    return id3;
}

/* what the file is: format, rates, size */
static void info_tech(const struct mp3entry *id3)
{
    char buf[48];
    if (id3->codectype)
        info_row("Format", rb->get_codec_string(id3->codectype));
    if (id3->bitrate)
    {
        rb->snprintf(buf, sizeof(buf), "%s%u kbps", id3->vbr ? "~" : "", id3->bitrate);
        info_row("Bitrate", buf);
    }
    if (id3->frequency)
    {
        rb->snprintf(buf, sizeof(buf), "%lu.%lu kHz", id3->frequency / 1000,
                     id3->frequency % 1000 / 100);
        info_row("Sample Rate", buf);
    }
    if (id3->filesize)
    {
        fmt_size(buf, sizeof(buf), id3->filesize >> 10);
        info_row("Size", buf);
    }
}

static void info_track(const char *file)
{
    char buf[48];
    struct mp3entry *id3 = info_id3_of(file);
    const char *slash = rb->strrchr(file, '/');
    info.title = "Track Info";
    rb->strlcpy(info.name, id3->title ? id3->title : slash ? slash + 1 : file,
                sizeof(info.name));
    info_row("Artist", id3->artist);
    info_row("Album", id3->album);
    if (id3->albumartist && (!id3->artist || rb->strcmp(id3->albumartist, id3->artist)))
        info_row("Album Artist", id3->albumartist);
    info_row("Genre", id3->genre_string);
    if (id3->year > 0)
    {
        rb->snprintf(buf, sizeof(buf), "%d", id3->year);
        info_row("Year", buf);
    }
    if (id3->tracknum > 0)
    {
        rb->snprintf(buf, sizeof(buf), "%d", id3->tracknum);
        info_row("Track", buf);
    }
    if (id3->discnum > 0)
    {
        rb->snprintf(buf, sizeof(buf), "%d", id3->discnum);
        info_row("Disc", buf);
    }
    if (id3->length)
    {
        fmt_length(buf, sizeof(buf), id3->length);
        info_row("Length", buf);
    }
    info_tech(id3);
}

/* a book's chapter: where it stands in the book and how far it was
   heard, then the file it is or is a part of */
static void info_chapter(const struct column *c, int k)
{
    char buf[48];
    const struct item *it = &c->items[k];
    info.title = "Chapter Info";
    rb->strlcpy(info.name, it->name, sizeof(info.name));
    /* Up next's chapters are bcol's rows, the book named there */
    info_row("Book", c->title ? c->title : bcol.title);
    info_row("Author", c->title ? c->author : bcol.author);
    rb->snprintf(buf, sizeof(buf), "%d of %d", k + 1, c->count);
    info_row("Chapter", buf);
    if (it->seek >= 0)      /* a part of its file */
    {
        fmt_length(buf, sizeof(buf), it->seek);
        info_row("Starts At", buf);
    }
    if (it->len > 0)
    {
        fmt_length(buf, sizeof(buf), it->len);
        info_row("Length", buf);
    }
    if (it->sort == EP_NEW)
        rb->strlcpy(buf, "Not started", sizeof(buf));
    else
        left_str(buf, sizeof(buf), it->sort, it->len - it->at, false);
    info_row("Status", buf);
    const char *slash = rb->strrchr(it->file, '/');
    info_row("File", slash ? slash + 1 : it->file);
    info_tech(info_id3_of(it->file));
}

static void cat_filters(const struct column *c, int k, struct column *n);

/* an album's, from the database: its tracks and their length */
static void info_album(const struct column *c, int k)
{
    char buf[48];
    struct column t;
    rb->memset(&t, 0, sizeof(t));
    cat_filters(c, k, &t);
    info.title = "Album Info";
    rb->strlcpy(info.name, c->items[k].name, sizeof(info.name));
    struct tagcache_search tcs;
    int count = 0, year = 0;
    unsigned long len = 0;
    bool tagged = false;
    if (rb->tagcache_search(&tcs, tag_title))
    {
        add_filters(&tcs, &t);
        while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
        {
            count++;
            len += MAX(0, rb->tagcache_get_numeric(&tcs, tag_length));
            year = MAX(year, (int)rb->tagcache_get_numeric(&tcs, tag_year));
            if (tagged)
                continue;
            tagged = true;
            if (entry_tag(&tcs, tag_albumartist, sub_buf, sizeof(sub_buf))
                || entry_tag(&tcs, tag_artist, sub_buf, sizeof(sub_buf)))
                info_row("Artist", sub_buf);
            if (entry_tag(&tcs, tag_genre, sub_buf, sizeof(sub_buf)))
                info_row("Genre", sub_buf);
        }
        rb->tagcache_search_finish(&tcs);
    }
    if (year > 0)
    {
        rb->snprintf(buf, sizeof(buf), "%d", year);
        info_row("Year", buf);
    }
    rb->snprintf(buf, sizeof(buf), "%d", count);
    info_row("Tracks", buf);
    if (len)
    {
        fmt_length(buf, sizeof(buf), len);
        info_row("Length", buf);
    }
}

/* over the menu it came from, which it gives back as it was */
static void info_open(const struct column *c, int k)
{
    scene_capture();
    info.n = info.top = 0;
    if (c->kind == K_ALBUMS)
        info_album(c, k);
    else if (c->kind == K_CHAPTERS)
        info_chapter(c, k);
    else
        info_track(c->items[k].file);
    view = V_INFO;
    go(TK_VIEW_OPEN, "info open");
}

/* the rows scroll by whole rows until the last one is up, with a margin
   under it: the last step can be less than a row */
#define INFO_MARGIN 12
/* the gap under the header: rows scrolled up fade out across it */
#define INFO_FADE   12
#define INFO_Y0     (HDR_Y + font_h[F_SUB] + INFO_FADE)
static int info_max_off(void)
{
    return MAX(0, info.n * INFO_ROW + INFO_MARGIN - (LCD_HEIGHT - INFO_Y0));
}

static bool info_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    switch (base)
    {
        case BUTTON_MENU:
            if (!(b & BUTTON_REL) || menu_long)
                return false;       /* held: the quick screen */
            scene_capture();
            view = V_NONE;
            go(TK_VIEW_CLOSE, "info close");
            return true;
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
            if (!(b & BUTTON_REL))
            {
                int top = clampi(info.top + (base == BUTTON_SCROLL_FWD ? 1 : -1), 0,
                                 (info_max_off() + INFO_ROW - 1) / INFO_ROW);
                if (top != info.top)
                    tick();
                info.top = top;
            }
            return true;
        case BUTTON_SELECT:
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            return true;
    }
    return false;
}

static void draw_info(int dx, int alpha)
{
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    unsigned fg = mix(C_BG, C_FG, alpha), muted = mix(C_BG, C_MUTED, alpha);
    text_a(x0, TITLE_Y, info.title, F_TITLE, C_FG, alpha);
    text_a(x0, HDR_Y, fitted(info.name, fit_len(info.name, F_SUB, W)), F_SUB, C_MUTED, alpha);
    /* the rows under the header only, a separator between two */
    int top = INFO_Y0 - INFO_FADE;
    use_clip(0, top, LCD_WIDTH, LCD_HEIGHT - top);
    int off = MIN(info.top * INFO_ROW, info_max_off());
    int i = MAX(0, off / INFO_ROW - 1), y = INFO_FADE + i * INFO_ROW - off;
    for (; i < info.n && y < LCD_HEIGHT - top; i++, y += INFO_ROW)
    {
        int lw = text_w(info.r[i].lab, F_SUB);
        text(x0, y + 4, info.r[i].lab, F_SUB, muted);
        const char *v = info.r[i].val;
        text_right(x0 + W, y + 2, fitted(v, fit_len(v, F_LIST, W - lw - 12)), F_LIST, fg);
        if (i + 1 < info.n)
            fill(x0, y + INFO_ROW - 2, W, 1, mix(C_BG, C_SEP, alpha));
    }
    use_full();
    /* scrolled: what went up fades into the ground across the gap */
    int xa = clampi(x0, 0, LCD_WIDTH), xb = clampi(x0 + W, 0, LCD_WIDTH);
    for (int j = 0; off && xb > xa && j < INFO_FADE; j++)
        veil(xa, top + j, xb - xa, 1, C_BG, 256 - 256 * j / INFO_FADE);
}

/* the wheel's own acceleration: notches this event is worth, more the
   faster it turns; 1 turned slowly */
static int wheel_notches(void)
{
#ifdef HAVE_WHEEL_ACCELERATION
    return MAX(1, button_apply_acceleration(button_get_data()));
#else
    return 1;
#endif
}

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
    int fd = rb->open(path, O_RDONLY);
    if (fd < 0)
        return at;
    int got = rb->read(fd, legal.buf + at, LEGAL_BUF - 1 - at);
    rb->close(fd);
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
    struct font *pf = rb->font_get(fonts[F_SUB]);
    while (*p)
    {
        while (*p == ' ')
            p++;
        const char *s = p, *brk = NULL;
        int w = 0;
        while (*p)
        {
            ucschar_t ch;
            const char *nx = (const char *)rb->utf8decode((const unsigned char *)p, &ch);
            if (*p == ' ')
                brk = p;
            w += rb->font_get_width(pf, ch);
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
        for (const char *p = legal.buf + from; p < legal.buf + at; p += rb->strlen(p) + 1)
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

static void legal_open(void)
{
    scene_capture();
    legal_load();
    legal.top = 0;
    view = V_LEGAL;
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
            view = V_NONE;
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
    text_a(x0, TITLE_Y, rb->str(LANG_LEGAL_NOTICES), F_TITLE, C_FG, alpha);
    char buf[128];
    int d = -1;
    for (int i = 0; i < NLEGAL; i++)
        if (legal.first[i] >= 0 && legal.first[i] <= legal.top)
            d = i;
    int span = legal_span();
    if (d < 0)
        rb->strlcpy(buf, "Not installed", sizeof(buf));
    else
        rb->snprintf(buf, sizeof(buf), "%s · %d%%", legal_docs[d].name,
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
            rb->memcpy(buf, legal.buf + legal.l[i].off, len);
            buf[len] = '\0';
            text_a(x0, y, buf, F_SUB, C_FG, alpha);
        }
    }
}

/* ---------- keyboard ---------- */
/* A ring of 29 keys around the text, laid out as the click wheel is: the
   thumb on the wheel lights the key under it, and a click anywhere on the
   wheel or SELECT types it. At 12 o'clock the next ring (ABC, abc, 123),
   space at 1, delete at 11, the 26 characters round the rest. Held, the
   wheel's buttons act on what their marks inside the ring show: MENU
   cancels, PLAY finishes, PREV / NEXT move the cursor. */
#define KB_CX       160
#define KB_CY       130
#define KB_RO       107     /* the ring's outer and inner radii */
#define KB_RI       81
#define KB_RM       ((KB_RO + KB_RI) / 2)
#define KB_N        29
#define KB_TOGGLE   0
#define KB_SPACE    1
#define KB_DEL      (KB_N - 1)
#define KB_SPW      160     /* a special key's width, tenths of a degree */
#define KB_CW       120     /* a character's */
#define KB_MAX      48      /* bytes of text */
#define KB_TEXT_W   124     /* the text's room, between the cursor's marks */
#define KB_MARK_D   58      /* the marks' distance from the centre */
#define T_KB_HOLD   600     /* ms a held button takes to act */
#define T_KB_STEP   120     /* ms between two cursor steps, held on */
#define T_KB_LIFT   150     /* ms: a key lit this late before the thumb
                               lifted was slid onto on the way */
enum { KR_UPPER, KR_LOWER, KR_OTHER, KR_N };
/* 123's: digits, what a file's name may hold, é è à ç */
static const char *const kb_other[KB_N - 3] = {
    "0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
    ".", ",", "-", "'", "!", "&", "(", ")", "+", "_", "#", "@",
    "\xc3\xa9", "\xc3\xa8", "\xc3\xa0", "\xc3\xa7",
};
static const char *const kb_next_ring[KR_N] = { "abc", "123", "ABC" };

static struct {
    char s[KB_MAX + 1];
    int len, cur;           /* bytes */
    bool presel;            /* the proposed text, which typing replaces */
    int ring, hl;           /* the ring shown, the key lit */
    int hl_prev;            /* the key lit before, since hl_t */
    unsigned long hl_t;
    bool touched;           /* the thumb on the wheel */
    bool typed;             /* a key typed since it came down */
    long down;              /* a wheel button pressed, not yet let go */
    int down_key;           /* the key lit as it went down */
    unsigned long down_t, step_t;
    bool fired;             /* held long enough: it acted */
    long swallow;           /* the button that closed the keyboard, until let go */
    const char *title;
    bool (*done)(const char *s);    /* false: the keyboard stays */
} kb;

/* a key's middle and half its width, tenths of a degree clockwise from
   12 o'clock */
static int kb_mid(int k)
{
    if (k == KB_TOGGLE)
        return 0;
    if (k == KB_SPACE)
        return KB_SPW;
    if (k == KB_DEL)
        return 3600 - KB_SPW;
    return 3 * KB_SPW / 2 + KB_CW / 2 + (k - 2) * KB_CW;
}

static int kb_half(int k)
{
    return (k == KB_TOGGLE || k == KB_SPACE || k == KB_DEL ? KB_SPW : KB_CW) / 2;
}

#ifdef HAVE_WHEEL_POSITION
static int kb_key_at(int a)
{
    if (a < KB_SPW / 2 || a >= 3600 - KB_SPW / 2)
        return KB_TOGGLE;
    if (a < 3 * KB_SPW / 2)
        return KB_SPACE;
    if (a >= 3600 - 3 * KB_SPW / 2)
        return KB_DEL;
    return clampi(2 + (a - 3 * KB_SPW / 2) / KB_CW, 2, KB_DEL - 1);
}

static int kb_adist(int a, int b)
{
    int d = ((a - b) % 3600 + 3600) % 3600;
    return d > 1800 ? 3600 - d : d;
}
#endif

/* key k's text on the ring shown; buf holds a letter */
static const char *kb_key_text(int k, char *buf)
{
    if (kb.ring == KR_OTHER)
        return kb_other[k - 2];
    buf[0] = (kb.ring == KR_UPPER ? 'A' : 'a') + k - 2;
    buf[1] = '\0';
    return buf;
}

/* the angle of (x, y), y down, tenths of a degree clockwise from 12
   o'clock; atan by a quadratic, 0.1 degree off at most */
static int kb_angle(int x, int y)
{
    int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    bool flat = ax > ay;
    int t = flat ? (ay << 12) / ax : (ax << 12) / ay;   /* 0..4096 */
    int u = t * (4096 - t) >> 12, v = 1402 + (380 * t >> 12);
    int a = ((4500 * t + u * v) >> 12) / 10;           /* from the nearer axis */
    if (flat)
        a = 900 - a;                                   /* from the vertical */
    if (x >= 0)
        return y < 0 ? a : 1800 - a;
    return y < 0 ? (3600 - a) % 3600 : 1800 + a;
}

/* a ring's arc: angles a0 to a1 clockwise (equal: all round), radii in px */
struct kb_arc { int a0, a1, ro, ri; unsigned c; };

/* arcs over each other, each pixel covered as much as it is: across the
   ring by its distance from the centre, along it by its angle */
static void kb_arcs(int cx, int cy, const struct kb_arc *l, int n)
{
    int ro = 0, ri = 1 << 14;
    for (int i = 0; i < n; i++)
    {
        ro = MAX(ro, l[i].ro);
        ri = MIN(ri, l[i].ri);
    }
    uint32_t sp[4];
    for (int i = 0; i < n && i < 4; i++)
        sp[i] = spread(l[i].c);
    for (int y = MAX(cy - ro - 1, 0); y <= MIN(cy + ro, LCD_HEIGHT - 1); y++)
    {
        /* half pixels from the centre, which sits on a pixel corner */
        int dy = 2 * (y - cy) + 1;
        int out = (2 * ro + 2) * (2 * ro + 2) - dy * dy;
        if (out <= 0)
            continue;
        int xo = (isqrt(out) + 1) / 2;
        int in = (2 * ri - 2) * (2 * ri - 2) - dy * dy;
        int xi = in > 0 ? isqrt(in) / 2 - 1 : -1;
        fb_data *row = fb + y * fb_stride;
        for (int x = MAX(cx - xo - 1, 0); x <= MIN(cx + xo, LCD_WIDTH - 1); x++)
        {
            int dx = 2 * (x - cx) + 1;
            if (xi > 0 && (dx < 0 ? -dx : dx) < 2 * xi)
                continue;
            int d2 = dx * dx + dy * dy, a = -1;
            for (int i = 0; i < n && i < 4; i++)
            {
                const struct kb_arc *k = &l[i];
                /* 32nds covered: 16 on the edge, a pixel's 32 across it */
                int co = 16 - 4 * (d2 - 4 * k->ro * k->ro) / k->ro;
                int ci = 16 + 4 * (d2 - 4 * k->ri * k->ri) / k->ri;
                int cov = clampi(MIN(co, ci), 0, 32);
                if (!cov)
                    continue;
                if (k->a0 != k->a1)
                {
                    if (a < 0)
                        a = kb_angle(dx, dy);
                    int span = (k->a1 - k->a0 + 3600) % 3600;
                    int u = (a - k->a0 + 3600) % 3600;
                    /* tenths of a degree inside the nearer end, out < 0 */
                    int e = u <= span ? MIN(u, span - u) : -MIN(u - span, 3600 - u);
                    /* to 32nds of a pixel at the ring's middle */
                    int ca = clampi(16 + e * (k->ro + k->ri) * 28 / 1000, 0, 32);
                    cov = cov * ca / 32;
                    if (!cov)
                        continue;
                }
                put_px(row + x, sp[i], cov);
            }
        }
    }
}

static void kb_glyph(int x, int y, const char *s, int f, unsigned c)
{
    int w, h;
    rb->font_getstringsize((const unsigned char *)s, &w, &h, fonts[f]);
    rb->lcd_setfont(fonts[f]);
    rb->lcd_set_foreground(c);
    rb->lcd_putsxy(x - w / 2, y - h / 2, (const unsigned char *)s);
}

static void kb_mask(int x, int y, int w, int h, const unsigned char *m, unsigned c, int vis)
{
    paint_mask(x - w / 2, y - h / 2, w, h, m, c, vis);
}

static bool kb_has_text(void)
{
    for (int i = 0; i < kb.len; i++)
        if (kb.s[i] != ' ')
            return true;
    return false;
}

static void draw_kb(int dx, int alpha)
{
    int cx = KB_CX + dx;
    unsigned pas = mix(C_BG, C_PASSIVE, alpha);
    unsigned spec = mix(C_BG, mix(C_BG, C_PASSIVE, 128), alpha);
    unsigned sel = mix(C_BG, C_SEL, alpha), fg = mix(C_BG, C_FG, alpha);
    unsigned onsel = mix(C_BG, C_ONSEL, alpha);
    text(10 + dx, SB_H + 4, kb.title, F_CAP, mix(C_BG, C_MUTED, alpha));

    int m = kb_mid(kb.hl), h = kb_half(kb.hl);
    struct kb_arc ring[3] = {
        { 0, 0, KB_RO, KB_RI, pas },
        { 3600 - 3 * KB_SPW / 2, 3 * KB_SPW / 2, KB_RO, KB_RI, spec },
        { (m - h + 3600) % 3600, (m + h) % 3600, KB_RO - 1, KB_RI + 1, sel },
    };
    kb_arcs(cx, KB_CY, ring, 3);

    bool chars = kb.hl != KB_TOGGLE && kb.hl != KB_SPACE && kb.hl != KB_DEL;
    for (int k = 0; k < KB_N; k++)
    {
        int deg = kb_mid(k) / 10;
        int x = cx + (int)(KB_RM * fp14_sin(deg) >> 14);
        int y = KB_CY - (int)(KB_RM * fp14_cos(deg) >> 14);
        bool on = k == kb.hl;
        if (k == KB_TOGGLE)
        {
            /* small, an icon more than a word: the selected font at half */
            const char *s = kb_next_ring[kb.ring];
            int w = text_w(s, F_HOME) / 2;
            text_scaled(s, F_HOME, (x - w / 2) << 8, (y - font_h[F_HOME] / 4) << 8,
                        128, 128, on ? C_ONSEL : C_SEL, alpha);
        }
        else if (k == KB_SPACE)
            kb_mask(x, y + 1, ART_KB_SPACE_W, ART_KB_SPACE_H, art_kb_space,
                    on ? C_ONSEL : C_SEL, alpha);
        else if (k == KB_DEL)
            kb_mask(x, y, ART_KB_DELETE_W, ART_KB_DELETE_H, art_kb_delete,
                    on ? C_ONSEL : C_SEL, alpha);
        else
        {
            /* the lit key and its neighbours larger */
            int d = chars ? (k > kb.hl ? k - kb.hl : kb.hl - k) : 2;
            char buf[2];
            kb_glyph(x, y, kb_key_text(k, buf), d == 0 ? F_HOME : d == 1 ? F_LISTB : F_CAP,
                     on ? onsel : fg);
        }
    }

    /* the marks, each where its button is; the one held fills its ring */
    static const struct { int x, y; long b; } mk[4] = {
        { 0, -KB_MARK_D, BUTTON_MENU }, { 0, KB_MARK_D, BUTTON_PLAY },
        { -71, 0, BUTTON_LEFT }, { 71, 0, BUTTON_RIGHT },
    };
    static const unsigned char *const art[4] = {
        art_kb_cancel, art_kb_done, art_kb_left, art_kb_right,
    };
    static const unsigned char aw[4] = {
        ART_KB_CANCEL_W, ART_KB_DONE_W, ART_KB_LEFT_W, ART_KB_RIGHT_W,
    };
    static const unsigned char ah[4] = {
        ART_KB_CANCEL_H, ART_KB_DONE_H, ART_KB_LEFT_H, ART_KB_RIGHT_H,
    };
    unsigned dim = mix(C_BG, C_MUTED, 160);
    for (int i = 0; i < 4; i++)
    {
        int x = cx + mk[i].x, y = KB_CY + mk[i].y;
        bool held = kb.down == mk[i].b && !kb.fired;
        int vis = alpha;
        if (mk[i].b == BUTTON_PLAY && !kb_has_text())
            vis = alpha * 3 / 8;
        if (held)
        {
            int p = (int)MIN((NOW_US() - kb.down_t) / 1000 * 3600 / T_KB_HOLD, 3599ul);
            struct kb_arc a[2] = {
                { 0, 0, 11, 9, pas },
                { 0, MAX(p, 1), 11, 9, sel },
            };
            kb_arcs(x, y, a, 2);
        }
        kb_mask(x, y, aw[i], ah[i], art[i], held ? C_SEL : dim, vis);
    }

    /* the text, scrolled to keep the cursor in its room */
    int fh = font_h[F_HEAD], ty = KB_CY - fh / 2;
    int tw = text_w(kb.s, F_HEAD);
    char pre[KB_MAX + 1];
    rb->strlcpy(pre, kb.s, (size_t)kb.cur + 1);
    int cw = text_w(pre, F_HEAD);
    int x0 = cx - KB_TEXT_W / 2, tx;
    if (tw <= KB_TEXT_W)
        tx = cx - tw / 2;
    else
        tx = x0 - clampi(cw - KB_TEXT_W / 2, 0, tw - KB_TEXT_W);
    if (kb.presel)
        fill(MAX(tx - 3, x0 - 3), ty, MIN(tw, KB_TEXT_W) + 6, fh, pas);
    use_clip(x0 - 3, ty, KB_TEXT_W + 6, fh);
    text(tx - (x0 - 3), 0, kb.s, F_HEAD, fg);
    if (!kb.presel)
        fill(tx + cw - (x0 - 3), 1, 2, fh - 2, sel);
    use_full();
}

static bool kb_word_start(void)
{
    return kb.cur == 0 || kb.s[kb.cur - 1] == ' ';
}

static void kb_clear(void)
{
    kb.s[0] = '\0';
    kb.len = kb.cur = 0;
    kb.presel = false;
}

static void kb_type(int k)
{
    if (k == KB_TOGGLE)
        kb.ring = (kb.ring + 1) % KR_N;
    else if (k == KB_DEL)
    {
        if (kb.presel)
            kb_clear();
        else if (kb.cur > 0)
        {
            int p = kb.cur - 1;
            while (p > 0 && ((unsigned char)kb.s[p] & 0xc0) == 0x80)
                p--;
            rb->memmove(kb.s + p, kb.s + kb.cur, kb.len - kb.cur + 1);
            kb.len -= kb.cur - p;
            kb.cur = p;
        }
        if (kb.ring == KR_LOWER && kb_word_start())
            kb.ring = KR_UPPER;
    }
    else
    {
        char buf[2];
        const char *t = k == KB_SPACE ? " " : kb_key_text(k, buf);
        int n = rb->strlen(t);
        if (kb.presel)
            kb_clear();
        if (kb.len + n > KB_MAX)
            return;
        rb->memmove(kb.s + kb.cur + n, kb.s + kb.cur, kb.len - kb.cur + 1);
        rb->memcpy(kb.s + kb.cur, t, n);
        kb.len += n;
        kb.cur += n;
        /* a word starts in capitals and goes on in small letters */
        if (k == KB_SPACE && kb.ring == KR_LOWER)
            kb.ring = KR_UPPER;
        else if (k != KB_SPACE && kb.ring == KR_UPPER)
            kb.ring = KR_LOWER;
    }
    tick();
    kb.typed = true;
#ifdef HAVE_WHEEL_POSITION
    /* typed with the thumb off the wheel: the next ring is one SELECT away */
    if (!kb.touched)
        kb.hl = KB_TOGGLE;
#endif
}

static void kb_move(int dir)
{
    int c = kb.cur;
    kb.presel = false;
    if (dir < 0 && c > 0)
        while (--c > 0 && ((unsigned char)kb.s[c] & 0xc0) == 0x80)
            ;
    else if (dir > 0 && c < kb.len)
        while (++c < kb.len && ((unsigned char)kb.s[c] & 0xc0) == 0x80)
            ;
    if (c != kb.cur)
        tick();
    kb.cur = c;
}

static void kb_close(void)
{
    kb.swallow = kb.down;   /* its release is not the list's */
    kb.down = 0;
    scene_capture();
    view = V_NONE;
    go(TK_VIEW_CLOSE, "keyboard close");
}

/* the keyboard over the screen, text in it, selected (typing replaces
   it) or not; done gets what was typed, and keeps the keyboard up
   returning false */
static void kb_open(const char *title, const char *text, bool presel,
                    bool (*done)(const char *s))
{
    rb->memset(&kb, 0, sizeof(kb));
    rb->strlcpy(kb.s, text, sizeof(kb.s));
    /* cut too long: on a character, not inside one */
    int n = rb->strlen(kb.s), p = n;
    while (p > 0 && ((unsigned char)kb.s[p - 1] & 0xc0) == 0x80)
        p--;
    if (p > 0 && ((unsigned char)kb.s[p - 1] & 0x80))
    {
        unsigned char lead = kb.s[p - 1];
        if (n - (p - 1) < (lead >= 0xf0 ? 4 : lead >= 0xe0 ? 3 : 2))
            kb.s[p - 1] = '\0';
    }
    kb.len = kb.cur = rb->strlen(kb.s);
    kb.presel = presel && kb.len;
    kb.ring = kb.presel || kb_word_start() ? KR_UPPER : KR_LOWER;
    kb.hl = KB_TOGGLE;
    kb.title = title;
    kb.done = done;
    scene_capture();
    view = V_KB;
    go(TK_VIEW_OPEN, "keyboard open");
}

static bool kb_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rel = b & BUTTON_REL, rep = b & BUTTON_REPEAT;
    switch (base)
    {
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
#ifndef HAVE_WHEEL_POSITION
            /* no thumb to follow: the turn walks round the ring */
            if (!rel && !kb.down)
            {
                kb.hl = (kb.hl + (base == BUTTON_SCROLL_FWD ? 1 : KB_N - 1)) % KB_N;
                tick();
            }
#endif
            break;
        case BUTTON_SELECT:
            if (!rel && !rep)
                kb_type(kb.hl);
            break;
        case BUTTON_MENU:
        case BUTTON_PLAY:
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            /* the key lit as the button went down is the one typed when it
               comes up: pressing the wheel moves the thumb on it */
            if (!rel && !rep && !kb.down)
            {
                kb.down = base;
                kb.down_key = kb.hl;
                kb.down_t = NOW_US();
                kb.fired = false;
            }
            else if (rel && base == kb.down)
            {
                if (!kb.fired)
                    kb_type(kb.down_key);
                kb.down = 0;
            }
            break;
    }
    return true;
}

/* a button held long enough acts, PREV / NEXT again while held; true
   while one is down */
static bool kb_step(void)
{
    if (view != V_KB || !kb.down)
        return false;
    unsigned long now = NOW_US();
    int dir = kb.down == BUTTON_LEFT ? -1 : kb.down == BUTTON_RIGHT ? 1 : 0;
    if (!kb.fired && now - kb.down_t >= T_KB_HOLD * 1000ul)
    {
        kb.fired = true;
        kb.step_t = now;
        if (kb.down == BUTTON_MENU)
            kb_close();
        else if (kb.down == BUTTON_PLAY)
        {
            if (kb_has_text() && kb.done(kb.s))
                kb_close();
        }
        else
            kb_move(dir);
    }
    else if (kb.fired && dir && now - kb.step_t >= T_KB_STEP * 1000ul)
    {
        kb.step_t = now;
        kb_move(dir);
    }
    return true;
}

#ifdef HAVE_WHEEL_POSITION
/* the key under the thumb, kept until it is a step past its edge; a key
   lit just before the thumb lifted was slid onto, the one before stays.
   true when the lit key changed */
static bool kb_wheel(void)
{
    if (view != V_KB)
        return false;
    int p = rb->wheel_status(), was = kb.hl;
    unsigned long now = NOW_US();
    if (p >= 0)
    {
        int a = (2 * p + 1) * 1800 / 96;    /* the step's middle */
        if (kb.down)
            ;                               /* typed as it went down */
        else if (!kb.touched || kb_adist(a, kb_mid(kb.hl)) > kb_half(kb.hl) + 40)
        {
            int k = kb_key_at(a);
            if (k != kb.hl)
            {
                kb.hl_prev = kb.hl;
                kb.hl = k;
                kb.hl_t = now;
            }
        }
        kb.touched = true;
    }
    else if (kb.touched)
    {
        kb.touched = false;
        if (kb.typed)
            kb.hl = KB_TOGGLE;
        else if (now - kb.hl_t < T_KB_LIFT * 1000ul)
            kb.hl = kb.hl_prev;
        kb.typed = false;
    }
    return kb.hl != was;
}
#endif

/* ---------- making playlists ---------- */
/* New Playlist; Add to Playlist, in a list's menu; Save as Playlist, in
   Up next's; Rename, Move and Delete, in a playlist's */
static void col_place(struct column *c, int s);
static void header_for(int d);
static void start_level(int to, const char *what);
static void reset_column(struct column *n, int level);
static void pl_path(const struct item *it, char *buf, size_t n);

static void pl_name_path(const char *name, const char *ext, char *buf, size_t n)
{
    const char *pd = pl_dir();
    rb->snprintf(buf, n, "%s%s%s.%s", pd, pd[rb->strlen(pd) - 1] == '/' ? "" : "/",
                 name, ext);
}

static bool pl_exists(const char *name)
{
    char path[MAX_PATH];
    pl_name_path(name, "m3u8", path, sizeof(path));
    if (rb->file_exists(path))
        return true;
    pl_name_path(name, "m3u", path, sizeof(path));
    return rb->file_exists(path);
}

static int pl_count(void)
{
    int n = 0;
    DIR *dir = rb->opendir(pl_dir());
    if (dir)
    {
        struct dirent *de;
        while ((de = rb->readdir(dir)))
            n += is_playlist((char *)de->d_name);
        rb->closedir(dir);
    }
    return n;
}

/* list c of playlists, at level d, read again: on the one named sel, else
   on the one it was on, else on the same row */
static void pl_reload(struct column *c, int d, const char *sel)
{
    static char keep[MAX_PATH];
    int s = c->sel;
    if (!sel && s < c->count && c->items[s].sort != PL_NEW)
    {
        rb->strlcpy(keep, c->items[s].name, sizeof(keep));
        sel = keep;
    }
    load_column(c);
    for (int i = 0; sel && i < c->count; i++)
        if (c->items[i].sort != PL_NEW && !rb->strcmp(c->items[i].name, sel))
        {
            s = i;
            break;
        }
    col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
    header_for(d);
}

/* a playlist made, written, renamed or deleted: the lists of playlists read
   again, the current one on the one named sel if given; the tracks listed
   read again when it is their playlist that was written; home's count */
static void pl_sync(const char *written, const char *sel)
{
    for (int d = 0; d <= depth; d++)
    {
        struct column *c = &cols[d];
        if (c->kind == K_PLAYLISTS && !c->pick)
            pl_reload(c, d, d == depth ? sel : NULL);
        else if (c->kind == K_PLTRACKS && written && !rb->strcmp(pl_file, written))
        {
            int s = c->sel;
            psel.on = false;    /* its rows are others now */
            psel.moving = 0;
            load_column(c);
            col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
            header_for(d);
        }
    }
    n_playlists = pl_count();
}

/* s without its spaces at either end, in name; false, said, when a file
   can't be named so */
static bool pl_trim(const char *s, char *name)
{
    while (*s == ' ')
        s++;
    rb->strlcpy(name, s, KB_MAX + 1);
    for (int n = rb->strlen(name); n > 0 && name[n - 1] == ' '; n--)
        name[n - 1] = '\0';
    if (name[0] == '.')
    {
        toast_show(TK_ERROR, TI_KIND, "Can't start with a dot", NULL);
        return false;
    }
    return true;
}

/* the playlist named s made, empty and open to write; its name in name,
   its file in path (MAX_PATH). -1, said, when it can't be. */
static int pl_create(const char *s, char *name, char *path)
{
    if (!pl_trim(s, name))
        return -1;
    if (pl_exists(name))
    {
        toast_show(TK_ERROR, TI_KIND, "Already exists", name);
        return -1;
    }
    rb->mkdir(pl_dir());
    pl_name_path(name, "m3u8", path, MAX_PATH);
    int fd = rb->open(path, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        toast_show(TK_ERROR, TI_KIND, "Couldn't create it", NULL);
    else
        pl_order_add(name, "m3u8");
    return fd;
}

/* a name a file can have, one the keyboard can show whole */
static bool pl_name_ok(const char *s)
{
    if (!s || !s[0] || s[0] == '.' || rb->strlen(s) > KB_MAX)
        return false;
    for (; *s; s++)
        if (rb->strchr("/\\:*?\"<>|", *s))
            return false;
    return true;
}

/* a new playlist's name: hint, when it can be one and is free; else the
   first free "Playlist N" */
static const char *pl_new_name(const char *hint)
{
    static char name[KB_MAX + 1];
    if (pl_name_ok(hint) && !pl_exists(hint))
        return hint;
    int n = 1;
    do
        rb->snprintf(name, sizeof(name), "Playlist %d", n++);
    while (pl_exists(name) && n < 1000);
    return name;
}

/* Add to Playlist: what the menu's row holds, a track, or an artist's, an
   album's, a genre's tracks. The playlists to choose from take the menu's
   place, in the top of its level's memory; those tracks are below. */
static struct {
    const char *file;           /* a track */
    struct column t;            /* or these */
    struct arena ta, pa;        /* the tracks', the playlists' */
    char src[MAX_PATH];         /* the playlist they are, if one */
} pick;

static const char *pick_at(int i) { return pick.file ? pick.file : pick.t.items[i].file; }
static int pick_n(void) { return pick.file ? 1 : pick.t.count; }

/* the n tracks of get() at the end of the playlist path, each on a line
   of its own; those it has already are left out, and counted in dup. How
   many went in, -1 when the file can't be written. */
static int pl_append(const char *path, int n, const char *(*get)(int), int *dup)
{
    static struct plreader r;
    char dir[MAX_PATH], ch = '\n';
    int have = 0, added = 0;
    *dup = 0;
    int fd = rb->open(path, O_RDWR);
    if (fd < 0)
        return -1;
    rb->strlcpy(dir, path, sizeof(dir));
    *rb->strrchr(dir, '/') = '\0';
    pl_open(&r, fd);
    while (have < PL_TRACKS && pl_line(&r, tcs_buf, sizeof(tcs_buf)))
    {
        if (tcs_buf[0] == '#')
            continue;
        pl_resolve(dir, tcs_buf, fn_buf, sizeof(fn_buf));
        pl_hs[have++].h = path_hash(db_rel(fn_buf));
    }
    rb->qsort(pl_hs, have, sizeof(pl_hs[0]), cmp_plhash);
    if (rb->lseek(fd, 0, SEEK_END) > 0)
    {
        rb->lseek(fd, -1, SEEK_END);
        rb->read(fd, &ch, 1);
        rb->lseek(fd, 0, SEEK_END);
    }
    if (ch != '\n' && ch != '\r')
        rb->write(fd, "\n", 1);
    for (int i = 0; i < n; i++)
    {
        const char *f = get(i);
        uint32_t h = path_hash(db_rel(f));
        int lo = 0, hi = have;
        while (lo < hi)
        {
            int mid = (lo + hi) / 2;
            if (pl_hs[mid].h < h)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo < have && pl_hs[lo].h == h)
            (*dup)++;
        else
        {
            rb->fdprintf(fd, "%s\n", f);
            added++;
        }
    }
    return rb->close(fd) >= 0 ? added : -1;
}

/* what pl_append() did, said */
static void added_toast(int added, int dup, const char *name)
{
    char t[32], d[40];
    if (added <= 0)
    {
        toast_show(added < 0 ? TK_ERROR : TK_INFO, TI_KIND,
                   added < 0 ? "Couldn't add to it" : "Already in playlist", name);
        return;
    }
    rb->snprintf(t, sizeof(t), "Added %d track%s", added, added == 1 ? "" : "s");
    rb->snprintf(d, sizeof(d), dup == 1 ? "%d was already there" : "%d were already there", dup);
    toast_show(TK_DONE, TI_KIND, t, dup ? d : name);
}

/* Select is over: the lists say so */
static void psel_end(void)
{
    psel.on = false;
    psel.moving = 0;
    for (int d = 0; d <= depth; d++)
        if (cols[d].kind == K_PLTRACKS)
            header_for(d);
}

/* a playlist's tracks, their paths alone, in t's memory */
static bool pl_paths(const char *path, struct column *t)
{
    static struct plreader r;
    struct arena *a = t->ar;
    char dir[MAX_PATH];
    a->items_used = a->str_used = 0;
    t->items = (struct item *)(void *)a->base;
    t->count = 0;
    int fd = rb->open(path, O_RDONLY);
    if (fd < 0)
        return false;
    rb->strlcpy(dir, path, sizeof(dir));
    *rb->strrchr(dir, '/') = '\0';
    pl_open(&r, fd);
    while (pl_line(&r, tcs_buf, sizeof(tcs_buf)))
    {
        if (tcs_buf[0] == '#')
            continue;
        pl_resolve(dir, tcs_buf, fn_buf, sizeof(fn_buf));
        struct item *it = arena_items(a, 1);
        if (!it)
            break;
        rb->memset(it, 0, sizeof(*it));
        it->file = arena_str(a, fn_buf);
        if (!it->file)
        {
            a->items_used -= sizeof(struct item);
            break;
        }
        t->count++;
    }
    rb->close(fd);
    return t->count > 0;
}

static void pick_open(void)
{
    struct column *c = &cols[depth - 1];
    struct arena *a = &arenas[depth];
    bool from_pl = c->kind == K_PLTRACKS, sel = from_pl && psel.on;
    bool track = (c->kind == K_TRACKS || from_pl) && !sel;
    size_t r = (track ? a->size : MIN(a->size / 4, (size_t)32 << 10)) & ~(size_t)15;
    pick.pa = (struct arena){ a->base + a->size - r, r, 0, 0 };
    pick.ta = (struct arena){ a->base, a->size - r, 0, 0 };
    rb->memset(&pick.t, 0, sizeof(pick.t));
    pick.t.kind = K_TRACKS;
    pick.t.ar = &pick.ta;
    pick.file = track ? c->items[c->sel].file : NULL;
    pick.src[0] = '\0';
    if (sel)
    {
        /* the rows checked, as the list orders them */
        pick.t.items = arena_items(&pick.ta, psel.n);
        if (!pick.t.items)
            return;
        for (int i = 0; i < c->count; i++)
            if (psel_has(i))
                pick.t.items[pick.t.count++] = c->items[i];
    }
    else if (c->kind == K_PLAYLISTS)
    {
        /* a playlist's tracks, into another */
        pl_path(&c->items[c->sel], pick.src, sizeof(pick.src));
        if (!pl_paths(pick.src, &pick.t))
            return;
    }
    else if (!track)
    {
        cat_filters(c, c->sel, &pick.t);
        if (!load_column(&pick.t))
            return;
    }
    /* the menu turns into the playlists */
    scene_capture();
    cap_held = true;
    depth--;
    struct column *n = &cols[depth + 1];
    reset_column(n, depth + 1);
    n->ar = &pick.pa;
    n->kind = K_PLAYLISTS;
    n->pick = true;
    load_column(n);
    /* a playlist's tracks go to another one */
    const char *own = from_pl ? pl_file : pick.src;
    for (int i = 1; own[0] && i < n->count; i++)
    {
        pl_path(&n->items[i], fn_buf, sizeof(fn_buf));
        if (!rb->strcasecmp(fn_buf, own))
        {
            rb->memmove(&n->items[i], &n->items[i + 1], (n->count - i - 1) * sizeof(struct item));
            n->count--;
            break;
        }
    }
    if (n->count > 1)
        col_place(n, 1);    /* the first playlist, New Playlist above it */
    header_for(depth + 1);
    start_level(depth + 1, "add to playlist");
    cap_held = false;
}

/* the tracks at the end of the playlist of row it, on a line of their own */
static void pick_add(const struct item *it)
{
    char path[MAX_PATH];
    int dup;
    pl_path(it, path, sizeof(path));
    int n = pl_append(path, pick_n(), pick_at, &dup);
    added_toast(n, dup, it->name);
    start_level(depth - 1, "back");
    pl_sync(path, NULL);
    psel_end();
}

/* the typed name, its spaces trimmed: a playlist of that name, empty and
   selected in the list; from Add to Playlist, with the tracks, and back on
   their list */
static bool pl_new_done(const char *s)
{
    char name[KB_MAX + 1], path[MAX_PATH];
    int fd = pl_create(s, name, path);
    if (fd < 0)
        return false;
    if (cols[depth].pick)
    {
        int dup;
        rb->close(fd);
        int n = pl_append(path, pick_n(), pick_at, &dup);
        added_toast(n, dup, name);
        depth--;        /* the keyboard closes on the tracks' list */
        pl_sync(path, NULL);
        psel_end();
        return true;
    }
    rb->close(fd);
    pl_sync(NULL, name);
    return true;
}

static void pl_new_open(void)
{
    /* an album, an artist, a genre added: its name proposed */
    const char *hint = NULL;
    if (cols[depth].pick)
    {
        const struct column *up = &cols[depth - 1];
        if (up->kind != K_TRACKS && up->kind != K_PLTRACKS)
            hint = up->items[up->sel].name;
    }
    kb_open("New Playlist", pl_new_name(hint), true, pl_new_done);
}

/* the playlist under the menu named s; the menu done, the list on it */
static bool pl_rename_done(const char *s)
{
    struct column *c = &cols[depth - 1];
    const struct item *it = &c->items[c->sel];
    const char *ext = it->name + rb->strlen(it->name) + 1;
    char name[KB_MAX + 1], from[MAX_PATH], to[MAX_PATH];
    if (!pl_trim(s, name))
        return false;
    if (rb->strcmp(name, it->name))
    {
        /* FAT names are one in either case: a change of case is free */
        if (rb->strcasecmp(name, it->name) && pl_exists(name))
        {
            toast_show(TK_ERROR, TI_KIND, "Already exists", name);
            return false;
        }
        pl_path(it, from, sizeof(from));
        pl_name_path(name, ext, to, sizeof(to));
        if (rb->rename(from, to) < 0)
        {
            toast_show(TK_ERROR, TI_KIND, "Couldn't rename it", NULL);
            return false;
        }
        if (rb->file_exists(PL_ORDER))
        {
            rb->snprintf(to, sizeof(to), "%s.%s", name, ext);
            pl_order_write(c, c->sel, to);
        }
    }
    depth--;            /* the keyboard closes on the list */
    pl_sync(NULL, name);
    return true;
}

static void pl_rename_open(void)
{
    const struct column *c = &cols[depth - 1];
    kb_open("Rename Playlist", c->items[c->sel].name, true, pl_rename_done);
}

/* the playlist under the menu deleted, the menu closed on the list */
static void pl_delete(void)
{
    struct column *c = &cols[depth - 1];
    const struct item *it = &c->items[c->sel];
    char path[MAX_PATH];
    pl_path(it, path, sizeof(path));
    bool ok = rb->remove(path) >= 0;
    toast_show(ok ? TK_DONE : TK_ERROR, TI_KIND, ok ? "Deleted" : "Couldn't delete it",
               it->name);
    if (ok && rb->file_exists(PL_ORDER))
        pl_order_write(c, c->sel, NULL);
    start_level(depth - 1, "back");
    if (ok)
        pl_sync(NULL, NULL);
}

/* a playlist file's tracks, by their place in it: in pl_hs, free once a
   list is loaded, where each one's lines start (h) and end (i). A track's
   are the lines since the one before it, with its line breaks; the first
   one's, its #EXTINF lines and its own. */
struct plscan { int n, len; int32_t ls, run; char pfx[7]; bool in, brk; };

/* the line from s->ls ended at at */
static void pl_scan_end(struct plscan *s, int32_t at)
{
    s->in = s->brk = false;
    if (s->pfx[0] != '#')
    {
        if (s->n < PL_TRACKS)
        {
            pl_hs[s->n].h = s->n ? pl_hs[s->n - 1].i : s->run >= 0 ? s->run : s->ls;
            pl_hs[s->n].i = at;
            s->brk = true;
        }
        s->n++;
        s->run = -1;
    }
    else if (s->len == 7 && !rb->strncasecmp(s->pfx, "#EXTINF", 7))
    {
        if (s->run < 0)
            s->run = s->ls;
    }
    else
        s->run = -1;
}

/* the tracks as load_pltracks counts them, a BOM skipped; how many, at
   most PL_TRACKS, -1 when unread; the file's length in size */
static int pl_scan(int fd, int32_t *size)
{
    static char buf[512];
    struct plscan s = { .run = -1 };
    int32_t pos = 0;
    int got;
    if (rb->read(fd, buf, 3) == 3 && !rb->memcmp(buf, "\xef\xbb\xbf", 3))
        pos = 3;
    if (rb->lseek(fd, pos, SEEK_SET) != pos)
        return -1;
    while ((got = rb->read(fd, buf, sizeof(buf))) > 0)
        for (int i = 0; i < got; i++, pos++)
        {
            char ch = buf[i];
            if (ch == '\n' || ch == '\r')
            {
                if (s.in)
                    pl_scan_end(&s, pos + 1);
                else if (s.brk)
                    pl_hs[s.n - 1].i = pos + 1;
            }
            else if (!s.in)
            {
                s.in = true;
                s.ls = pos;
                s.pfx[0] = ch;
                s.len = 1;
            }
            else if (s.len < 7)
                s.pfx[s.len++] = ch;
        }
    if (got < 0)
        return -1;
    if (s.in)
        pl_scan_end(&s, pos);
    *size = pos;
    return MIN(s.n, PL_TRACKS);
}

/* bytes from to to of in, onto out; a line break after them when nl and
   they end without one */
static bool pl_copy(int in, int out, int32_t from, int32_t to, bool nl)
{
    static char buf[512];
    char last = '\n';
    if (rb->lseek(in, from, SEEK_SET) != from)
        return false;
    while (from < to)
    {
        int n = rb->read(in, buf, MIN((int32_t)sizeof(buf), to - from));
        if (n <= 0 || rb->write(out, buf, n) != n)
            return false;
        last = buf[n - 1];
        from += n;
    }
    return !nl || last == '\n' || last == '\r' || rb->write(out, "\n", 1) == 1;
}

/* the open playlist written again, its tracks in list c's order but row
   drop's, each with its lines; those past the list after them, what is
   around them where it was. The file is replaced: the core plays on from
   the one it has open, and finds its track again by name when resumed. */
#define DROP_SEL    (-2)    /* pl_rewrite's drop: the rows checked */
static bool pl_rewrite(const struct column *c, int drop)
{
    char tmp[MAX_PATH];
    int32_t size = 0;
    int in = rb->open(pl_file, O_RDONLY);
    if (in < 0)
        return false;
    int n = pl_scan(in, &size), out = -1;
    bool ok = n > 0 && n >= c->count;    /* else changed since it was read */
    if (ok)
    {
        rb->snprintf(tmp, sizeof(tmp), "%s.tmp", pl_file);
        out = rb->open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0666);
        ok = out >= 0 && pl_copy(in, out, 0, pl_hs[0].h, false);
    }
    for (int j = 0; ok && j < n; j++)
    {
        int t = j < c->count ? c->items[j].idx : j;
        ok = j == drop || (drop == DROP_SEL && psel_has(j))
             || pl_copy(in, out, pl_hs[t].h, pl_hs[t].i, true);
    }
    ok = ok && pl_copy(in, out, pl_hs[n - 1].i, size, true);
    if (out >= 0)
        ok = rb->close(out) >= 0 && ok;
    rb->close(in);
    if (ok)
        ok = rb->remove(pl_file) >= 0 && rb->rename(tmp, pl_file) >= 0;
    else if (out >= 0)
        rb->remove(tmp);
    return ok;
}

/* the track under the menu out of its playlist, or the tracks checked;
   the menu closed on the list */
static void pl_track_remove(void)
{
    start_level(depth - 1, "back");
    if (!pl_rewrite(&cols[depth], psel.on ? DROP_SEL : cols[depth].sel))
        toast_show(TK_ERROR, TI_KIND, "Couldn't remove it", NULL);
    pl_sync(pl_file, NULL);
}

/* the selected row of c lifted, none above floor; fill, if any, reads a
   row the list has not read yet */
static void lift_start(struct column *c, int floor, void (*fill)(struct column *, int))
{
    lift.c = c;
    lift.from = c->sel;
    lift.floor = floor;
    lift.fill = fill;
}

/* the lifted row a place down or up; the list keeps it only once dropped */
static void lift_step(int dir)
{
    struct column *c = lift.c;
    int k = c->sel, nk = k + dir;
    if (nk < lift.floor || nk >= c->count)
        return;
    if (lift.fill && !c->items[k].name)
        lift.fill(c, k);
    if (lift.fill && !c->items[nk].name)
        lift.fill(c, nk);
    struct item t = c->items[k];
    c->items[k] = c->items[nk];
    c->items[nk] = t;
    tick();
    select_row(c, nk);
}

/* the lifted row let go: where it is, or back where it was */
static void lift_drop(bool keep)
{
    struct column *c = lift.c;
    int k = c->sel, f = lift.from;
    lift.c = NULL;
    if (keep)
        return;
    struct item t = c->items[k];
    if (k > f)
        rb->memmove(&c->items[f + 1], &c->items[f], (k - f) * sizeof(t));
    else
        rb->memmove(&c->items[k], &c->items[k + 1], (f - k) * sizeof(t));
    c->items[f] = t;
    select_row(c, f);
}

/* the tracks checked lifted as one row, where the first of them was: the
   others close up around it. They wait past the list's end, in its
   memory; the row takes the first one's cover, on the second's. */
static char grp_name[24], grp_sub[96];
static void grp_lift(void)
{
    struct column *c = &cols[depth];
    struct arena *sa = &arenas[depth + 1];
    struct item *park = (struct item *)(void *)sa->base;
    int n = psel.n, m = c->count - n, p = -1, u = 0, s = 0;
    if (n * sizeof(struct item) > sa->size || !arena_items(c->ar, 1))
    {
        toast_show(TK_ERROR, TI_KIND, "Couldn't move them", NULL);
        return;
    }
    if (plf.c == c)
        plf_stop();
    for (int i = 0; i < c->count; i++)
        if (psel_has(i))
        {
            if (p < 0)
                p = u;
            park[s++] = c->items[i];
        }
        else
            c->items[u++] = c->items[i];
    rb->memmove(&c->items[p + 1], &c->items[p], (m - p) * sizeof(struct item));
    rb->memcpy(&c->items[m + 1], park, n * sizeof(struct item));
    struct item *b = &c->items[p];
    rb->memset(b, 0, sizeof(*b));
    rb->snprintf(grp_name, sizeof(grp_name), "%d tracks", n);
    grp_sub[0] = '\0';
    for (int i = 0; i < n && rb->strlen(grp_sub) < sizeof(grp_sub) - 3; i++)
    {
        if (i)
            rb->strlcat(grp_sub, ", ", sizeof(grp_sub));
        rb->strlcat(grp_sub, park[i].name, sizeof(grp_sub));
    }
    b->name = grp_name;
    b->sub = grp_sub;
    b->file = park[0].file;
    b->key = park[0].key;
    if (n > 1)
    {
        b->file2 = park[1].file;
        b->key2 = park[1].key;
    }
    c->count = m + 1;
    psel.moving = n;
    col_place(c, p);
    lift_start(c, 0, NULL);
    header_for(depth);
}

/* dropped: the tracks go where their row is, in the file too; or nothing
   moved. The list is read again either way. */
static void grp_drop(bool keep)
{
    struct column *c = lift.c;
    int n = psel.moving, q = c->sel, m = c->count - 1;
    lift.c = NULL;
    if (keep)
    {
        struct item *park = (struct item *)(void *)arenas[depth + 1].base;
        rb->memcpy(park, &c->items[m + 1], n * sizeof(struct item));
        rb->memmove(&c->items[q + n], &c->items[q + 1], (m - q) * sizeof(struct item));
        rb->memcpy(&c->items[q], park, n * sizeof(struct item));
        c->count = m + n;
        if (!pl_rewrite(c, -1))
            toast_show(TK_ERROR, TI_KIND, "Couldn't move them", NULL);
    }
    pl_sync(pl_file, NULL);
}

/* a playlist lifted, or a playlist's track: the wheel moves it among the
   others, under New Playlist; SELECT drops it there, MENU puts it back.
   Nothing else acts. */
static bool pl_move_handle(long b)
{
    struct column *c = lift.c;
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rel = b & BUTTON_REL, rep = b & BUTTON_REPEAT;
    if ((base == BUTTON_SCROLL_FWD || base == BUTTON_SCROLL_BACK) && !rel)
        lift_step(base == BUTTON_SCROLL_FWD ? 1 : -1);
    else if (psel.moving)
    {
        if ((base == BUTTON_SELECT && !rel && !rep) || (base == BUTTON_MENU && rel))
        {
            grp_drop(base == BUTTON_SELECT);
            tick();
        }
    }
    else if (base == BUTTON_SELECT && !rel && !rep)
    {
        bool moved = c->sel != lift.from;
        lift_drop(true);
        if (moved && c->kind == K_PLAYLISTS)
            pl_order_write(c, -1, NULL);
        else if (moved)
        {
            if (!pl_rewrite(c, -1))
                toast_show(TK_ERROR, TI_KIND, "Couldn't move it", NULL);
            pl_sync(pl_file, NULL);
        }
        tick();
    }
    else if (base == BUTTON_MENU && rel)
    {
        lift_drop(false);
        tick();
    }
    return true;
}

/* Up next, as it plays, in a new playlist named s; its menu done */
static bool q_save_done(const char *s)
{
    char name[KB_MAX + 1], path[MAX_PATH];
    int fd = pl_create(s, name, path);
    if (fd < 0)
        return false;
    struct playlist_track_info info;
    int amount = rb->playlist_amount(), first = rb->playlist_get_first_index(NULL);
    for (int i = 0; i < amount; i++)
        if (rb->playlist_get_track_info(NULL, (first + i) % amount, &info) >= 0)
            rb->fdprintf(fd, "%s\n", info.filename);
    rb->close(fd);
    toast_show(TK_DONE, TI_KIND, "Playlist saved", name);
    qm_reset();
    pl_sync(NULL, NULL);
    return true;
}

/* ---------- Equalizer ---------- */
/* five bands on the core's first five, a preset or Custom's own gains; the
   precut follows the highest gain so nothing clips. The core's bands and
   their menus stay as they were for whoever wants ten */
#define EQ_N            5
#define EQ_MAXDB        12
#define T_EQ_MOVE       200
#define T_EQ_SUB        260
enum { EP_OFF, EP_BASS, EP_TREBLE, EP_VOCAL, EP_LOUD, EP_CUSTOM, EP_N };
static const char *const ep_name[EP_N] = {
    "Off", "Bass Boost", "Treble Boost", "Vocal", "Loudness", "Custom",
};
static const signed char ep_gain[EP_CUSTOM][EQ_N] = {
    { 0, 0, 0, 0, 0 }, { 6, 4, 0, 0, 0 }, { 0, 0, 0, 3, 6 },
    { -2, 0, 4, 3, 0 }, { 6, 2, -1, 1, 5 },
};
static const short eq_hz[EQ_N] = { 60, 250, 1000, 4000, 12000 };
static const char *const eq_lab[EQ_N] = { "60", "250", "1k", "4k", "12k" };
static const char *const eq_hzs[EQ_N] = { "60 Hz", "250 Hz", "1 kHz", "4 kHz", "12 kHz" };

static struct {
    int sel;                    /* the preset in focus */
    bool custom;                /* Custom open */
    int band;                   /* its band in focus */
    int g[EQ_N];                /* Custom's gains */
    struct tween curve[EQ_N];   /* what the curve and knobs show, dB * 256 */
    struct tween scroll, sub;   /* the list's offset, px; Custom's share */
    /* opened from the quick screen's Audio Effects: what was under it,
       back as it was when the view closes */
    bool from_qs, np, q, home;
    int view;
} eq;
static void makeup_to(int cb);
static void makeup_step(bool now);

/* Custom's gains, five bits a band */
static void eq_custom_get(int g[EQ_N])
{
    unsigned v = rb->global_settings->shell_eq_custom;
    for (int i = 0; i < EQ_N; i++)
    {
        int f = (v >> (5 * i)) & 31;
        g[i] = f & 16 ? f - 32 : f;
    }
}

static void eq_custom_put(const int g[EQ_N])
{
    unsigned v = 0;
    for (int i = 0; i < EQ_N; i++)
        v |= (unsigned)(g[i] & 31) << (5 * i);
    rb->global_settings->shell_eq_custom = v;
}

static void eq_gains(int p, int g[EQ_N])
{
    if (p == EP_CUSTOM)
        eq_custom_get(g);
    else
        for (int i = 0; i < EQ_N; i++)
            g[i] = ep_gain[p][i];
}

/* the preset the core's settings are; Custom when they are none */
static int eq_current(void)
{
    const struct user_settings *gs = rb->global_settings;
    if (!gs->eq_enabled)
        return EP_OFF;
    for (int p = EP_BASS; p < EP_CUSTOM; p++)
    {
        int i = 0;
        for (; i < EQ_NUM_BANDS; i++)
        {
            const struct eq_band_setting *b = &gs->eq_band_settings[i];
            if (b->gain != (i < EQ_N ? ep_gain[p][i] * 10 : 0)
                || (i < EQ_N && b->cutoff != eq_hz[i]))
                break;
        }
        if (i == EQ_NUM_BANDS)
            return p;
    }
    return EP_CUSTOM;
}

static const char *eq_name(void)
{
    return ep_name[eq_current()];
}

/* the gains to the core, heard at once; the bands past five go quiet */
static void eq_set(const int g[EQ_N])
{
    struct user_settings *gs = rb->global_settings;
    int top = 0;
    for (int i = 0; i < EQ_NUM_BANDS; i++)
    {
        struct eq_band_setting *b = &gs->eq_band_settings[i];
        if (i < EQ_N)
        {
            b->type = !i ? EQ_FILTER_LOW_SHELF
                    : i == EQ_N - 1 ? EQ_FILTER_HIGH_SHELF : EQ_FILTER_PEAK;
            b->cutoff = eq_hz[i];
            b->q = 7;
            b->gain = g[i] * 10;
            top = MAX(top, b->gain);
        }
        else
            b->gain = 0;
    }
    gs->eq_precut = top;
    gs->eq_enabled = true;
    dsp_eq_enable(true);
    dsp_set_eq_precut(top);
    makeup_to(dsp_makeup());
    for (int i = 0; i < EQ_NUM_BANDS; i++)
        dsp_set_eq_coefs(i, &gs->eq_band_settings[i]);
}

/* the curve's place, by theme; the list under it */
static const short eq_cy[3] = { 74, 84, 72 };
#define EQ_CH           48
#define EQ_LIST_Y       (eq_cy[clampi(rb->global_settings->shell_theme, 0, 2)] + EQ_CH + 10)

/* the list's offset that keeps a row above the one in focus; the last row
   stops 8 px over the bottom */
static int eq_scroll_for(int sel)
{
    int content = EP_N * ROW_H + ROW_SEL_H - ROW_H + 8;
    int room = LCD_HEIGHT - EQ_LIST_Y;
    return clampi((sel - 1) * ROW_H, 0, MAX(content - room, 0));
}

/* the curve to the preset in focus, the list after it */
static void eq_aim(unsigned long now)
{
    int g[EQ_N];
    if (eq.sel == EP_CUSTOM)
        rb->memcpy(g, eq.g, sizeof(g));
    else
        eq_gains(eq.sel, g);
    for (int i = 0; i < EQ_N; i++)
        tw_go(&eq.curve[i], g[i] * 256, now, T_EQ_MOVE);
    tw_go(&eq.scroll, eq_scroll_for(eq.sel), now, T_EQ_MOVE);
}

static bool eq_moving(void)
{
    if (view != V_EQ)
        return false;
    unsigned long now = NOW_US();
    bool m = tw_moving(&eq.scroll, now) || tw_moving(&eq.sub, now);
    for (int i = 0; i < EQ_N; i++)
        m |= tw_moving(&eq.curve[i], now);
    return m;
}

/* the view, over what the caller has just captured */
static void eq_open(void)
{
    eq.sel = eq_current();
    eq.custom = false;
    eq_custom_get(eq.g);
    int g[EQ_N];
    eq_gains(eq.sel, g);
    for (int i = 0; i < EQ_N; i++)
        tw_set(&eq.curve[i], g[i] * 256);
    tw_set(&eq.scroll, eq_scroll_for(eq.sel));
    tw_set(&eq.sub, 0);
    view = V_EQ;
    go(TK_VIEW_OPEN, "eq open");
}

static void eq_enter(void)
{
    scene_capture();
    eq.from_qs = false;
    eq_open();
}

static void eq_close(void)
{
    scene_capture();
    if (eq.from_qs)
    {
        /* back to the quick screen's Audio Effects, over what it was over */
        view = eq.view;
        np_open = eq.np;
        q_open = eq.q;
        home_on = eq.home;
        qs_open = true;
        qs_page = 1;
        qs_sel = 0;
        eq.from_qs = false;
    }
    else
        view = V_NONE;
    go(TK_VIEW_CLOSE, "eq close");
}

/* Custom: its gains heard as they are set, kept as it closes */
static void eq_custom_open(bool open)
{
    unsigned long now = NOW_US();
    if (open)
    {
        eq_custom_get(eq.g);
        eq_set(eq.g);
    }
    else
    {
        eq_custom_put(eq.g);
        rb->settings_save();
    }
    eq.custom = open;
    tw_go(&eq.sub, open ? 256 : 0, now, T_EQ_SUB);
    eq_aim(now);
    session_mark(open ? "eq custom" : "eq list");
}

/* the wheel, SELECT, PREV / NEXT and a short MENU are the screen's */
static bool eq_handle(long b)
{
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rel = b & BUTTON_REL, rep = b & BUTTON_REPEAT;
    unsigned long now = NOW_US();
    switch (base)
    {
        case BUTTON_SCROLL_FWD:
        case BUTTON_SCROLL_BACK:
        {
            if (rel)
                return true;
            int dir = base == BUTTON_SCROLL_FWD ? 1 : -1;
            if (eq.custom)
            {
                int v = clampi(eq.g[eq.band] + dir, -EQ_MAXDB, EQ_MAXDB);
                if (v != eq.g[eq.band])
                {
                    eq.g[eq.band] = v;
                    tick();
                    eq_set(eq.g);
                    tw_go(&eq.curve[eq.band], v * 256, now, T_EQ_MOVE);
                }
            }
            else
            {
                int s = clampi(eq.sel + dir, 0, EP_N - 1);
                if (s != eq.sel)
                {
                    eq.sel = s;
                    tick();
                    eq_aim(now);
                }
            }
            return true;
        }
        case BUTTON_SELECT:
            if (rel || rep)
                return true;
            if (eq.custom)
                eq_custom_open(false);
            else if (eq.sel == EP_CUSTOM)
                eq_custom_open(true);
            else
            {
                if (eq.sel == EP_OFF)
                {
                    rb->global_settings->eq_enabled = false;
                    dsp_eq_enable(false);
                    makeup_to(dsp_makeup());
                }
                else
                {
                    int g[EQ_N];
                    eq_gains(eq.sel, g);
                    eq_set(g);
                }
                rb->settings_save();
                session_mark("eq preset");
            }
            return true;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
            if (!rel && eq.custom)
            {
                int k = clampi(eq.band + (base == BUTTON_RIGHT ? 1 : -1), 0, EQ_N - 1);
                if (k != eq.band)
                {
                    eq.band = k;
                    tick();
                }
            }
            return true;
        case BUTTON_MENU:
            if (!rel || menu_long)
                return false;       /* held: the quick screen */
            if (eq.custom)
                eq_custom_open(false);
            else
                eq_close();
            return true;
    }
    return false;
}

/* a mark of the curve's: a dot where it is round, a square elsewhere */
static void eq_mark(int x, int y, unsigned c, int alpha)
{
    int r = met->radius ? 4 : 0;
    fill_r(x - 4, y - 4, 8, 8, r, c, alpha);
    fill_r(x - 2, y - 2, 4, 4, r / 2, C_BG, alpha);
}

/* the list of presets under the curve of the one in focus */
static void draw_eq_list(int dx, int alpha)
{
    unsigned long now = NOW_US();
    int cy = eq_cy[clampi(rb->global_settings->shell_theme, 0, 2)], mid = cy + EQ_CH / 2;
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    unsigned acc = C_ACCENT;

    text_a(x0, TITLE_Y, "Equalizer", F_TITLE, C_FG, alpha);

    /* the curve: Catmull-Rom through the bands, 3 px a dB, in 1/64 px;
       its axis the text's colour at 1/8, over what is under it */
    fill_a(x0, mid, W, 1, C_FG, alpha / 8);
    int px[EQ_N], py[EQ_N];
    for (int i = 0; i < EQ_N; i++)
    {
        int v = clampi(tw_at(&eq.curve[i], now), -10 * 256, 10 * 256);
        px[i] = (x0 + 8 + (W - 16) * i / (EQ_N - 1)) * 64;
        py[i] = mid * 64 - v * 3 / 4;
    }
    int lx = px[0], ly = py[0];
    for (int i = 0; i < EQ_N - 1; i++)
    {
        int p0 = py[MAX(i - 1, 0)], p1 = py[i], p2 = py[i + 1], p3 = py[MIN(i + 2, EQ_N - 1)];
        for (int s = 1; s <= 12; s++)
        {
            /* t in 1/12 */
            long t = s, t2 = t * t, t3 = t2 * t;
            long y = (2L * p1 * 1728 + (p2 - p0) * t * 144 + (2L * p0 - 5L * p1 + 4L * p2 - p3) * t2 * 12
                      + (3L * p1 - p0 - 3L * p2 + p3) * t3) / 3456;
            int x = px[i] + (px[i + 1] - px[i]) * s / 12;
            capsule(lx, ly, x, (int)y, 96, acc, alpha);
            lx = x;
            ly = (int)y;
        }
    }
    for (int i = 0; i < EQ_N; i++)
        eq_mark(px[i] / 64, (py[i] + 32) / 64, acc, alpha);

    /* the presets, the active one checked; rows leaving the top fade */
    int on = eq_current(), top = EQ_LIST_Y;
    int y = top - tw_at(&eq.scroll, now);
    for (int k = 0; k < EP_N && y < LCD_HEIGHT; k++)
    {
        bool sel = k == eq.sel;
        int h = sel ? ROW_SEL_H : ROW_H;
        int ra = alpha * clampi((y - (top - ROW_H)) * 256 / ROW_H, 0, 256) / 256;
        if (ra > 0)
        {
            unsigned ink = sel ? C_ONSEL : C_FG;
            if (sel)
                fill_r(x0 - 4, y, W + 8, h, met->radius, C_SEL, ra);
            /* at an opacity: opened from the quick screen, the view comes
               in over Now Playing's cover */
            int ty = y + (h - font_h[F_LIST]) / 2, xr = x0 + W - (sel ? 4 : 0);
            text_a(x0 + (sel ? SEL_INDENT : 0), ty, ep_name[k], sel ? F_LISTB : F_LIST,
                   ink, ra);
            if (k == EP_CUSTOM)
            {
                xr -= text_w(">", F_LIST);
                text_a(xr, ty, ">", F_LIST, ink, ra);
                xr -= 8;
            }
            if (k == on)
                w_check(xr - CHECK_W, y + h / 2, sel ? C_ONSEL : acc, ra);
        }
        y += h;
    }
}

/* Custom: five sliders, the one in focus the accent's */
static void draw_eq_custom(int dx, int alpha)
{
    unsigned long now = NOW_US();
    int x0 = HOME_X + dx, W = LCD_WIDTH - 2 * HOME_X;
    bool round = met->radius;
    int top = HDR_Y + 36, bot = 196, mid = (top + bot) / 2, half = (bot - top) / 2;
    int tw = round ? 6 : 4;
    unsigned soft = mix(C_BG, C_MUTED, 180);
    char s[32];

    text_a(x0, TITLE_Y, "Custom", F_TITLE, C_FG, alpha);
    int g = eq.g[eq.band];
    rb->snprintf(s, sizeof(s), "%s · %s%d dB", eq_hzs[eq.band], g > 0 ? "+" : "", g);
    text_a(x0, HDR_Y, s, F_SUB, C_MUTED, alpha);

    /* the centre line, the text's colour at 1/8, over what is under it */
    for (int x = 0; x < W; x += 5)
        fill_a(x0 + x, mid, 2, 1, C_FG, alpha / 8);
    for (int i = 0; i < EQ_N; i++)
    {
        bool f = i == eq.band;
        unsigned col = f ? C_ACCENT : soft;
        int cx = x0 + W * (2 * i + 1) / (2 * EQ_N);
        int y = mid - tw_at(&eq.curve[i], now) * half / (EQ_MAXDB * 256);
        /* the track the settings' sliders have */
        fill_r(cx - tw / 2, top, tw, bot - top, round ? tw / 2 : 0, C_SURFACE, alpha);
        if (y != mid)
            fill_a(cx - tw / 2, MIN(y, mid), tw, MAX(y - mid, mid - y), col, alpha);
        if (round)
        {
            int d = f ? 16 : 12;
            fill_r(cx - d / 2, y - d / 2, d, d, d / 2, col, alpha);
        }
        else
        {
            int kw = f ? 28 : 22, kh = f ? 10 : 8;
            fill_a(cx - kw / 2, y - kh / 2, kw, kh, col, alpha);
        }
        /* at an opacity: going back, the list's last row passes under */
        text_a(cx - text_w(eq_lab[i], F_SUB) / 2, bot + 8, eq_lab[i], F_SUB,
               f ? C_FG : C_MUTED, alpha);
    }
}

static void draw_eq(int dx, int alpha)
{
    int p = tw_at(&eq.sub, NOW_US());
    if (p < 256)
        draw_eq_list(dx - 24 * p / 256, alpha * (256 - p) / 256);
    if (p > 0)
        draw_eq_custom(dx + 24 * (256 - p) / 256, alpha * p / 256);
}

/* ---------- full frame ---------- */

/* one node, between its state in the scene being left and the one being
   entered; alpha 0..256, st_* drive the staircase of an entering list */
static void draw_node_body(const struct node *a, const struct node *b, int p, int alpha,
                           int st_ms, int st_step)
{
    switch (NKIND(b->id))
    {
        case ND_TITLE:
        {
            if (a->title.home && b->title.home)
                break;          /* home draws its own labels */
            const char *pa, *na, *pb, *nb;
            title_of(a->title.d, &pa, &na);
            title_of(b->title.d, &pb, &nb);
            if (a->title.home || b->title.home)
            {
                /* the entry's label grows into its section's title, or back:
                   the same string in the two fonts, laid on each other, the
                   label's giving way early to the title's */
                int q = a->title.home ? p : 256 - p;    /* 256: the title end */
                int x8 = a->title.x * 256 + (b->title.x - a->title.x) * p;
                int y8 = a->title.y * 256 + (b->title.y - a->title.y) * p;
                text_morph(nb, F_HOME, F_TITLE, x8, y8, q, clampi(q * 3, 0, 256),
                           C_FG, alpha);
                break;
            }
            if (sets_morph)
            {
                /* into a settings category: "Settings" steps left and
                   dims, the category's label grows from its row into the
                   title right behind it */
                int q = b->title.d == 1 ? p : 256 - p;  /* 256: in the category */
                int tx = lerp(HOME_X, HOME_X - TITLE_STEP, q);
                text_a(tx, TITLE_Y, home_names[section], F_TITLE, mix(C_FG, C_MUTED, q),
                       alpha);
                int lx, ly;
                sub_label_at(&lx, &ly);
                int ex = HOME_X - TITLE_STEP + text_w(sub_pre(), F_TITLE);
                int x8 = lx * 256 + (ex - lx) * q, y8 = ly * 256 + (TITLE_Y - ly) * q;
                text_morph(cols[0].items[cols[0].sel].name, F_LISTB, F_TITLE, x8, y8, q,
                           clampi(q * 3, 0, 256),
                           mix(C_ONSEL, C_FG, clampi(q * 2, 0, 256)), alpha);
                break;
            }
            /* the title slides 48 px per level, cross-fading when its
               text changes */
            int tx = lerp(a->title.x, b->title.x, p);
            if (!rb->strcmp(pa, pb) && !rb->strcmp(na, nb))
                draw_title(tx, b->title.d, alpha);
            else
            {
                int fo = clampi(256 - 2 * p, 0, 256), fi = clampi(2 * p - 256, 0, 256);
                if (fo) draw_title(tx, a->title.d, fo * alpha / 256);
                if (fi) draw_title(tx, b->title.d, fi * alpha / 256);
            }
            break;
        }
        case ND_HOME:
            draw_home(lerp(a->band.relx, b->band.relx, p), alpha, st_ms, st_step);
            break;
        case ND_HPANEL:
            draw_hpanel(lerp(a->band.relx, b->band.relx, p), alpha);
            break;
        case ND_HDR:
            if ((b->id & 15) == HDR_COUNT)      /* each level fits it to its width */
                draw_count(p < 128 ? a->hdr.d : b->hdr.d, lerp(a->hdr.x, b->hdr.x, p),
                           lerp(a->hdr.y, b->hdr.y, p), alpha);
            else
                draw_header(b->hdr.d, lerp(a->hdr.x, b->hdr.x, p),
                            lerp(a->hdr.y, b->hdr.y, p), alpha);
            break;
        case ND_LIST:
        {
            /* a column that slides out of the screen, or in from it, keeps
               the vertical geometry of the end where it is on view: the
               deeper level moves the header, and interpolating its layout
               would lift the column as it travels sideways */
            struct slotpos sa = a->list.s, sb = b->list.s;
            bool offa = sa.x + sa.w <= 0, offb = sb.x + sb.w <= 0;
            if (offa != offb)
            {
                const struct slotpos *v = offa ? &sb : &sa;
                sa.top = sb.top = v->top;
                sa.focus = sb.focus = v->focus;
                sa.anchor = sb.anchor = v->anchor;
                sa.fol = sb.fol = v->fol;
            }
            draw_column(&cols[b->list.col], &sa, &sb, p,
                        lerp(a->list.act, b->list.act, p), alpha, st_ms, st_step);
            break;
        }
        case ND_SHEET:
        {
            /* the Now Playing sheet sweeps up over the browser */
            int py = lerp(a->sheet.py, b->sheet.py, p);
            int op = clampi((LCD_HEIGHT - py) * 256 / (LCD_HEIGHT - SB_H), 0, 256);
            /* cubed: the shade clears far faster than the sheet uncovers, so
               what comes back into view is already at full brightness instead
               of crossing the screen as a grey band */
            op = op * op / 256 * op / 256;
            darken(SB_H, py, 32 - 16 * op / 256);
            /* a view's page over Now Playing slides with nothing under the
               sheet: its ground would cover the view on its way out */
            if (!(tk_on && (tkind == TK_VIEW_OPEN || tkind == TK_VIEW_CLOSE)))
                fill(0, py, LCD_WIDTH, LCD_HEIGHT - py, C_BG);
            cur_py = py;
            break;
        }
        case ND_BART:
        case ND_ART:
        {
            /* a pair with one end on the browser and the other on the
               sheet is measured from where the sheet comes to rest:
               riding the sheet while it moves would make the cover
               chase a target and dip on its way */
            int base = a->rel && b->rel ? cur_py : SB_H;
            int ay = (a->rel ? base : 0) + a->rect.y;
            int by = (b->rel ? base : 0) + b->rect.y;
            /* in 1/256 px: a cover that flies or shrinks moves by fractions
               of a pixel, the scaler does not round it to whole ones */
            int x8 = a->rect.x * 256 + (b->rect.x - a->rect.x) * p;
            int y8 = ay * 256 + (by - ay) * p;
            int w8 = a->rect.w * 256 + (b->rect.w - a->rect.w) * p;
            int h8 = a->rect.h * 256 + (b->rect.h - a->rect.h) * p;
            /* the cover on its way out belongs to the sheet: the sheet
               wipes it from the top as it goes down. Carrying it down
               instead moves a solid block 25 px a frame, and the panel
               is still taking the frame before, so it shows the cover
               at several heights at once */
            int cut = a->id == NID(ND_ART, 1) ? cur_py : -LCD_HEIGHT;
            int dim = lerp(a->rect.dim, b->rect.dim, p);
            /* on home the cover stays on the panel, whatever its size */
            int xcut = lerp(a->rect.panel ? HPANEL_X : 0, b->rect.panel ? HPANEL_X : 0, p);
            if ((x8 >> 8) < LCD_WIDTH)
                draw_art(a, b, p, x8, y8, w8, h8, alpha * (256 - dim) / 256, xcut, cut);
            break;
        }
        case ND_NPMETA:
        case ND_NPPROG:
        case ND_NPCHIPS:
        {
            int base = a->rel && b->rel ? cur_py : SB_H;
            int ay = (a->rel ? base : 0) + a->band.rely;
            int by = (b->rel ? base : 0) + b->band.rely;
            int x = lerp(a->band.relx, b->band.relx, p), y = lerp(ay, by, p);
            if (NKIND(b->id) == ND_NPMETA)
                draw_np_meta(x, y, alpha);
            else if (NKIND(b->id) == ND_NPPROG)
                draw_np_prog(x, y, alpha);
            else
                draw_np_chips(x, y, alpha);
            break;
        }
        case ND_QS:
        {
            int y = lerp(a->band.rely, b->band.rely, p);
            int qa = group_begin(y, LCD_HEIGHT - y, alpha);
            draw_qs(y, qa);
            group_end();
            break;
        }
        case ND_VIEW:
            if (b->band.view == V_STORAGE)
                draw_storage(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_INFO)
                draw_info(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_KB)
                draw_kb(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_EQ)
                draw_eq(lerp(a->band.relx, b->band.relx, p), alpha);
            else if (b->band.view == V_LEGAL)
                draw_legal(lerp(a->band.relx, b->band.relx, p), alpha);
            else
                draw_clock(lerp(a->band.relx, b->band.relx, p), alpha);
            break;
        case ND_QUEUE:
            draw_queue(lerp(a->rect.x, b->rect.x, p), cur_py);
            break;
        case ND_SB:
            draw_statusbar(lerp(a->sb.w, b->sb.w, p));
            break;
        case ND_STACK:
        {
            /* only in flight: at rest the rows draw their own covers */
            int k = b->id & 15;
            if (!(stack_pair >> k & 1))
                break;
            int x = lerp(a->stack.x, b->stack.x, p), y = lerp(a->stack.y, b->stack.y, p);
            /* shed early on the way out of the stack, put on late on the
               way into it */
            int lines = a->stack.lines == b->stack.lines ? b->stack.lines
                      : a->stack.lines > b->stack.lines ? 256 - clampi(2 * p, 0, 256)
                      : clampi(2 * p - 256, 0, 256);
            if (k)
                draw_stack_back(x, y, b->stack.key, b->stack.ukey, b->stack.file, lines,
                                alpha);
            else
                draw_stack_front(x, y, stack_pair & 2, b->stack.key, b->stack.ukey,
                                 b->stack.file, lines, alpha);
            break;
        }
        default:
            break;
    }
}

/* the slowest node of the frame goes to the log: what a frame that came
   late spent its time on */
static void draw_node(const struct node *a, const struct node *b, int p, int alpha,
                      int st_ms, int st_step)
{
    unsigned long t0 = NOW_US();
    draw_node_body(a, b, p, alpha, st_ms, st_step);
    unsigned long dt = NOW_US() - t0;
    if (dt > node_worst_us)
    {
        node_worst_us = dt;
        node_worst_kind = NKIND(b->id);
    }
}

static void draw_frame(void)
{
    use_full();
    art_frame_begin();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);   /* clear_display skips in DRMODE_FG */
    cur_py = SB_H;
    us_art = 0;
    node_worst_us = 0;
    node_worst_kind = -1;
    text_max_us = text_sum_us = 0;
    n_b = scene_build(sc_b);
    {
        int ta = scene_find(sc_a, n_a, NID(ND_TITLE, 0));
        int tb = scene_find(sc_b, n_b, NID(ND_TITLE, 0));
        title_morph = tk_on && ta >= 0 && tb >= 0
                      && sc_a[ta].title.home != sc_b[tb].title.home;
        sets_morph = tk_on && ta >= 0 && tb >= 0 && subtitled()
                     && !sc_a[ta].title.home && !sc_b[tb].title.home
                     && sc_a[ta].title.d + sc_b[tb].title.d == 1;
        stack_pair = 0;
        for (int k = 0; tk_on && k < 2; k++)
            if (scene_find(sc_a, n_a, NID(ND_STACK, k)) >= 0
                && scene_find(sc_b, n_b, NID(ND_STACK, k)) >= 0)
                stack_pair |= 1 << k;
    }

    scr_frame_begin();
    int ms = (int)((now_us - tk_t0) / 1000);
    /* the layers are the kinds, in enum nkind's order, during a transition
       as after it. What leaves sits no higher than the lowest node that
       arrives, so it slips under it instead of fading over it */
    int low = ND_KINDS;
    for (int i = 0; tk_on && i < n_b; i++)
        if (scene_find(sc_a, n_a, sc_b[i].id) < 0)
            low = MIN(low, NKIND(sc_b[i].id));
    for (int kind = 0; kind < ND_KINDS; kind++)
    {
        if (!tk_on)
        {
            for (int i = 0; i < n_b; i++)
                if (NKIND(sc_b[i].id) == kind)
                    draw_node(&sc_b[i], &sc_b[i], 256, 256, 0, 0);
            continue;
        }
        for (int i = 0; i < n_a; i++)
        {
            const struct node *a = &sc_a[i];
            if (MIN(NKIND(a->id), low) != kind
                || (!tk_unpaired(a->id) && scene_find(sc_b, n_b, a->id) >= 0))
                continue;
            struct fx f = fx_for(a->id, FX_OUT, tkind);
            struct node out = *a;
            node_delta(&out, &f);
            int p = ease(clampi((ms - f.delay) * 256 / f.dur, 0, 256));
            draw_node(a, &out, p, f.fade ? 256 - p : 256,
                      ms - f.delay, -f.stagger);
        }
        for (int i = 0; i < n_b; i++)
        {
            const struct node *b = &sc_b[i];
            if (NKIND(b->id) != kind)
                continue;
            int j = tk_unpaired(b->id) ? -1 : scene_find(sc_a, n_a, b->id);
            struct fx f = fx_for(b->id, j >= 0 ? FX_PAIR : FX_IN, tkind);
            int p = ease(clampi((ms - f.delay) * 256 / f.dur, 0, 256));
            struct node in = j >= 0 ? sc_a[j] : *b;
            if (j < 0)
                node_delta(&in, &f);
            draw_node(&in, b, p, j < 0 && f.fade ? p : 256,
                      ms - f.delay, j < 0 ? f.stagger : 0);
        }
    }
    if (!tk_on)
        scr_frame_end();
}

/* ---------- navigation ---------- */
static void header_base(int d);
/* a level's header; where rows are checked, how many are in the count's
   place */
static void header_for(int d)
{
    /* the picker's exit menu shows the header of the level under it */
    if (at_exit(d))
    {
        hdrs[d] = hdrs[d - 1];
        return;
    }
    header_base(d);
    const struct column *c = &cols[d];
    struct header *h = &hdrs[d];
    char buf[48];
    if (c->kind == K_MENU && d && cols[d - 1].kind == K_PLTRACKS && psel.on)
    {
        rb->snprintf(buf, sizeof(buf), "%d selected", psel.n);
        set_header(d, buf, cols[d - 2].items[cols[d - 2].sel].name, "");
    }
    else if (c->kind == K_PLTRACKS && c->count && c->items[0].sort == PT_ADD)
        rb->strlcpy(h->count, "No tracks", sizeof(h->count));
    else if (c->kind == K_PLTRACKS && psel.on)
    {
        if (psel.moving)
            rb->snprintf(h->count, sizeof(h->count), "Moving %d tracks", psel.moving);
        else if (psel.n)
            rb->snprintf(h->count, sizeof(h->count), "%d selected", psel.n);
        else
            rb->strlcpy(h->count, "Nothing selected", sizeof(h->count));
        h->hot = true;
    }
    else if (addt.on && c->kind != K_MENU)
    {
        char cnt[80];
        if (wide_at(d) && art_at(d))       /* beside the cover: no room for the playlist */
        {
            if (addt.n)
                rb->snprintf(cnt, sizeof(cnt), "%d selected", addt.n);
            else
                rb->strlcpy(cnt, "Nothing selected", sizeof(cnt));
        }
        else if (addt.n)
            rb->snprintf(cnt, sizeof(cnt), "%d selected for %s", addt.n, addt.name);
        else
            rb->snprintf(cnt, sizeof(cnt), "Nothing selected for %s", addt.name);
        if (at_pane(d) || c->kind == K_ROOT)
        {
            /* the count alone, on its full-width line */
            h->lines = 0;
            h->sub[0] = '\0';
        }
        rb->strlcpy(h->count, fitted(cnt, fit_len(cnt, F_SUB, hdr_w(d))),
                    sizeof(h->count));
        h->hot = addt.n > 0;
        h->busy = false;
        h->apart = true;
    }
}

/* the levels' headers once the rows checked changed */
static void hdr_all(void)
{
    for (int d = 0; d <= depth; d++)
        header_for(d);
}

static void header_base(int d)
{
    struct column *c = &cols[d];
    char count[48];
    const char *noun = c->kind == K_ARTISTS ? "artist" : c->kind == K_ALBUMS ? "album"
                     : c->kind == K_GENRES ? "genre" : "track";
    if (c->kind == K_ROOT)
    {
        struct tagcache_stat *st = rb->tagcache_get_stat();
        if (st && st->ready)
            rb->snprintf(count, sizeof(count), "%d tracks", st->total_entries);
        else
            rb->strlcpy(count, "Database not ready", sizeof(count));
        set_header(d, fonts_missing ? "Fonts missing: UI font" : "All music", "", count);
        hdr_db(d);
        return;
    }
    if (c->kind == K_SETS)
    {
        set_header(d, "", "", "");
        return;
    }
    /* the selection reviewed: what it holds, the count its own line */
    if (c->review)
    {
        rb->snprintf(count, sizeof(count), "%d track%s", c->count, c->count == 1 ? "" : "s");
        set_header(d, "Selection", "", count);
        return;
    }
    /* a menu: the row it is for, its detail or what its list is of */
    if (c->kind == K_MENU)
    {
        const struct column *up = &cols[d - 1];
        const struct item *it = &up->items[up->sel];
        char sb[96];
        /* Rebuild Library's question: what it costs. The play counts,
           ratings and positions live in the database alone, and are
           carried over only from one that can still be read. */
        const char *sub = up->kind != K_PANEL ? row_sub(up, it, sb, sizeof(sb))
                          : tagcache_is_usable() ? "Playback stops. Play counts are kept."
                          : "Playback stops. Play counts are lost.";
        if (!sub || !sub[0])
            sub = up->kind == K_TRACKS || up->kind == K_EPISODES || up->kind == K_PLTRACKS
                  ? hdrs[d - 1].ctx[0] : "";
        rb->strlcpy(count, sub, sizeof(count));
        set_header(d, it->name, count, "");
        return;
    }
    /* the languages: the row that opened them, and how many */
    if (c->kind == K_LANGS)
    {
        rb->snprintf(count, sizeof(count), "%d languages", c->count);
        set_header(d, cols[d - 1].items[cols[d - 1].sel].name, "", count);
        return;
    }
    /* a category: its name is in the title */
    if (c->kind == K_PANEL)
    {
        const char *sub = "";
#if BATTERY_CAPACITY_INC > 0
        if (c->ps->src == battery_rows)     /* the charge, as General's row says it */
            sub = info_value(INFO_BATTERY, count, sizeof(count));
#endif
        set_header(d, titled(d) ? "" : cols[d - 1].items[cols[d - 1].sel].name, "", sub);
        return;
    }
    if (c->kind == K_SOON)
    {
        set_header(d, titled(d) && section == H_SETTINGS ? "" : soon_ctx, "", soon_count);
        if (soon_db)
            hdr_db(d);
        return;
    }
    if (c->kind == K_SHOWS || c->kind == K_EPISODES)
    {
        int unread = 0;
        for (int i = 0; i < c->count; i++)
            unread += c->kind == K_EPISODES && c->items[i].sort == EP_NEW;
        if (c->kind == K_SHOWS)
            rb->snprintf(count, sizeof(count), "%d unplayed", shows_unread);
        else if (unread)
            rb->snprintf(count, sizeof(count), "%d episodes, %d unplayed", c->count, unread);
        else
            rb->snprintf(count, sizeof(count), "%d episode%s", c->count, c->count == 1 ? "" : "s");
        set_header(d, c->kind == K_SHOWS ? "All shows"
                      : titled(d) ? "" : cols[d - 1].items[cols[d - 1].sel].name,
                   "", count);
        if (c->kind == K_SHOWS)
            hdr_db(d);
        return;
    }
    if (c->kind == K_BOOKS)
    {
        int prog = 0;
        for (int i = 0; i < c->count; i++)
            prog += c->items[i].sort == EP_PROG;
        if (prog)
            rb->snprintf(count, sizeof(count), "%d books, %d under way", c->count, prog);
        else
            rb->snprintf(count, sizeof(count), "%d book%s", c->count, c->count == 1 ? "" : "s");
        set_header(d, "All books", "", count);
        hdr_db(d);
        return;
    }
    if (c->kind == K_CHAPTERS)
    {
        int m = MIN(rb->snprintf(count, sizeof(count), "%d chapter%s \xc2\xb7 ", c->count,
                                 c->count == 1 ? "" : "s"), (int)sizeof(count) - 1);
        bool any = false, all = true;
        for (int i = 0; i < c->count; i++)
        {
            any |= c->items[i].sort != EP_NEW;
            all &= c->items[i].sort == EP_DONE;
        }
        left_str(count + m, sizeof(count) - m, all ? EP_DONE : any ? EP_PROG : EP_NEW,
                 book_left(c), true);
        set_header(d, c->title ? c->title : "", c->author ? c->author : "", count);
        return;
    }
    if (c->kind == K_PLAYLISTS && c->pick)
    {
        /* what is added, and to what */
        if (cols[d - 1].kind == K_PLTRACKS && psel.on)
            rb->snprintf(count, sizeof(count), "%d track%s", psel.n, psel.n == 1 ? "" : "s");
        set_header(d, cols[d - 1].kind == K_PLTRACKS && psel.on
                      ? count : cols[d - 1].items[cols[d - 1].sel].name,
                   "Add to Playlist", "");
        return;
    }
    if (c->kind == K_PLAYLISTS || c->kind == K_PLTRACKS)
    {
        const char *what = c->kind == K_PLAYLISTS ? "playlist" : "track";
        /* New Playlist is not one */
        int n = c->count - (c->kind == K_PLAYLISTS && c->count && c->items[0].sort == PL_NEW);
        rb->snprintf(count, sizeof(count), "%d %s%s", n, what, n == 1 ? "" : "s");
        set_header(d, c->kind == K_PLAYLISTS ? "All playlists"
                      : cols[d - 1].items[cols[d - 1].sel].name, "", count);
        return;
    }
    fmt_count(count, sizeof(count), c->count, noun);
    /* how the column was reached, or what it belongs to */
    const struct column *up = &cols[d - 1];
    if (up->kind == K_ROOT)
    {
        if (c->recent)
        {
            /* "recently played" takes two lines of its own: a count of
               the tracks last heard would say nothing more */
            int n = c->count - (c->count && rc_prev(c, 0));
            if (n)
                count[0] = '\0';
            else
                rb->strlcpy(count, "No tracks yet", sizeof(count));
        }
        set_header(d, root_ctx[up->sel], "", count);
        return;
    }
    const struct item *it = &up->items[up->sel];
    const char *sub = "";       /* an album's tracks: its artist */
    if (c->kind == K_TRACKS && up->kind == K_ALBUMS)
    {
        const struct column *art = &cols[d - 2];
        if (it->sub)
            sub = it->sub;
        else if (art->kind == K_ARTISTS)
            sub = art->items[art->sel].name;
    }
    set_header(d, it->name, sub, count);
}

static void start_level(int to, const char *what)
{
    scene_capture();
    int from = depth;
    depth = to;
    go(to > from ? TK_IN : TK_OUT, what);
}

static void reset_column(struct column *n, int level)
{
    if (plf.c == n)
        plf_stop();
    rb->memset(n, 0, sizeof(*n));
    n->ar = &arenas[level];
    n->open_row = 0;
    tw_set(&n->open_tw, 256);
    n->close_row = -1;
}

/* the loop ends, for the charging screen (charge_go) or after USB
   (usb_back) */
static bool quit, usb_back;
static bool charge_go;          /* turned off with power in: the charging screen */
static long charge_toast_at;    /* tick: power came in, the toast if no host takes it */

/* the volume limit, a custom setting in the core: an int one here, so it
   slides, worded in the volume overlay's percent; none at the top */
static const char *vlim_format(char *buf, size_t size, int v, const char *unit)
{
    (void)unit;
    if (v >= rb->sound_max(SOUND_VOLUME))
        return rb->str(LANG_OFF);
    rb->snprintf(buf, size, "%d%%", vol_pct(v));
    return buf;
}

/* a limit below the volume brings the volume down to it at once */
static void vlim_apply(int v)
{
    (void)v;
    rb->sound_set(SOUND_VOLUME, rb->global_status->volume);
}

static const struct settings_list *vlim_setting(void)
{
    static struct int_setting info = {
        .option_callback = vlim_apply, .formatter = vlim_format,
    };
    static struct settings_list s = {
        .flags = F_INT_SETTING | F_T_INT | F_NO_WRAP,
        .lang_id = LANG_VOLUME_LIMIT,
        .int_setting = &info,
    };
    info.step = 1;          /* the wheel's step on the volume too */
    info.min = rb->sound_min(SOUND_VOLUME);
    info.max = rb->sound_max(SOUND_VOLUME);
    s.setting = &rb->global_settings->volume_limit;
    return &s;
}

/* ---------- audio effects ---------- */
/* The analog volume makes up for the DSP's cuts ahead of its boosts
   (dsp_makeup): down at once, up once the audio already in the buffer, cut
   less, has played (1/4 s while an effect is being set, low latency), so
   neither change is heard louder for a moment */
static struct {
    int to;                 /* tenth dB, where it goes at at */
    unsigned long at;       /* 0: nothing pending */
} mk;

static void makeup_to(int cb)
{
    if (cb <= sound_get_dsp_boost())
    {
        mk.at = 0;
        sound_set_dsp_boost(cb);
    }
    else
    {
        mk.to = cb;
        mk.at = NOW_US() + 350000;
    }
}

static void makeup_step(bool now)
{
    if (mk.at && (now || TIME_AFTER(NOW_US(), mk.at)))
    {
        mk.at = 0;
        sound_set_dsp_boost(mk.to);
    }
}

/* The PCM buffer holds seconds already through the DSP: kept to 1/4 s
   while an effect is being set (the Equalizer, Audio Effects, the quick
   screen's), what is chosen is heard as it is chosen */
static void low_latency(bool on)
{
    static bool was;
    if (on != was)
    {
        was = on;
        rb->pcmbuf_set_low_latency(on);
    }
}

/* the settings of Audio Effects the core words or applies otherwise: an
   int one each here, with its own words and callback */
static const struct settings_list *own_int(struct settings_list *s, struct int_setting *i,
                                           int *v, int min, int max, int step,
                                           const char *(*fmt)(char *, size_t, int, const char *),
                                           void (*cb)(int))
{
    i->min = min;
    i->max = max;
    i->step = step;
    i->formatter = fmt;
    i->option_callback = cb;
    s->flags = F_INT_SETTING | F_T_INT;
    s->int_setting = i;
    s->setting = v;
    return s;
}

/* Stereo Width: 100 % is the record as it is */
static const char *sw_format(char *buf, size_t size, int v, const char *unit)
{
    (void)unit;
    if (v == 100)
        return "Normal";
    rb->snprintf(buf, size, "%d%%", v);
    return buf;
}
static void sw_apply(int v) { rb->sound_set(SOUND_STEREO_WIDTH, v); }

/* Bass Depth, the core's bass enhancement, in its four steps */
static const char *pct_off_format(char *buf, size_t size, int v, const char *unit)
{
    (void)unit;
    if (!v)
        return rb->str(LANG_OFF);
    rb->snprintf(buf, size, "%d%%", v);
    return buf;
}
static void pbe_set(int v)
{
    dsp_pbe_enable(v);
    makeup_to(dsp_makeup());
}

/* Volume Leveling: the compressor in three strengths, with a soft knee and
   its make-up gain, so quiet passages rise as loud ones come down;
   compressor settings set elsewhere are Custom */
enum { LV_OFF, LV_LIGHT, LV_MEDIUM, LV_STRONG, LV_CUSTOM };
static const char *const lv_name[] = { "Off", "Light", "Medium", "Strong", "Custom" };
static const signed char lv_threshold[] = { 0, -6, -12, -18 };   /* dB */
static const signed char lv_ratio[] = { 0, 0, 1, 2 };           /* 2:1, 4:1, 6:1 */
static int lv;

static int lv_current(void)
{
    const struct compressor_settings *c = &rb->global_settings->compressor_settings;
    if (!c->threshold)
        return LV_OFF;
    for (int l = LV_LIGHT; l <= LV_STRONG; l++)
        if (c->threshold == lv_threshold[l] && c->ratio == lv_ratio[l] && c->knee == 1
            && c->makeup_gain == 1 && c->attack_time == 5 && c->release_time == 500)
            return l;
    return LV_CUSTOM;
}

static const char *lv_format(char *buf, size_t size, int v, const char *unit)
{
    (void)buf; (void)size; (void)unit;
    return lv_name[clampi(v, 0, LV_CUSTOM)];
}

static void lv_set(int v)
{
    if (v > LV_STRONG)
        return;
    struct compressor_settings *c = &rb->global_settings->compressor_settings;
    c->threshold = lv_threshold[v];
    if (v)
    {
        c->ratio = lv_ratio[v];
        c->knee = 1;
        c->makeup_gain = 1;
        c->attack_time = 5;
        c->release_time = 500;
    }
    dsp_set_compressor(c);
}

/* Normalize Volume: ReplayGain, by album, by track when shuffled, kept from
   clipping; or off */
static bool sc;

static void sc_set(bool on)
{
    struct replaygain_settings *r = &rb->global_settings->replaygain_settings;
    r->type = on ? REPLAYGAIN_SHUFFLE : REPLAYGAIN_OFF;
    r->noclip = true;
    replaygain_update();
}

#if BATTERY_CAPACITY_INC > 0
/* the switch off: the stock battery's capacity again, applied as its own
   row would */
static void big_batt_set(bool on)
{
    if (on)
        return;
    struct user_settings *gs = rb->global_settings;
    const struct settings_list *s = rb->find_setting(&gs->battery_capacity);
    gs->battery_capacity = BATTERY_CAPACITY_DEFAULT;
    if (s && s->int_setting->option_callback)
        s->int_setting->option_callback(gs->battery_capacity);
}
#endif

/* a row's setting: the core's, or one of those above */
static const struct settings_list *prow_setting(const struct prow *p)
{
    static struct settings_list ss[3];
    static struct int_setting si[3];
    struct user_settings *gs = rb->global_settings;
    if (p->off == offsetof(struct user_settings, volume_limit))
        return vlim_setting();
    if (p->off == offsetof(struct user_settings, stereo_width))
        return own_int(&ss[0], &si[0], &gs->stereo_width, 0, 250, 5, sw_format, sw_apply);
    if (p->off == offsetof(struct user_settings, pbe))
        return own_int(&ss[1], &si[1], &gs->pbe, 0, 100, 25, pct_off_format, pbe_set);
    if (p->off == offsetof(struct user_settings, compressor_settings.threshold))
    {
        lv = lv_current();
        return own_int(&ss[2], &si[2], &lv, LV_OFF, LV_STRONG, 1, lv_format, lv_set);
    }
#if BATTERY_CAPACITY_INC > 0
    if (p->off == OFF_BIG_BATT)
    {
        static struct settings_list s;
        static struct bool_setting b = { big_batt_set, LANG_ON, LANG_OFF, NULL };
        s.flags = F_BOOL_SETTING | F_T_BOOL;
        s.bool_setting = &b;
        s.setting = &big_batt;
        return &s;
    }
#endif
    if (p->off == offsetof(struct user_settings, replaygain_settings.type))
    {
        static struct settings_list s;
        static struct bool_setting b = { sc_set, LANG_ON, LANG_OFF, NULL };
        sc = gs->replaygain_settings.type != REPLAYGAIN_OFF;
        s.flags = F_BOOL_SETTING | F_T_BOOL;
        s.bool_setting = &b;
        s.setting = &sc;
        return &s;
    }
    return rb->find_setting((char *)gs + p->off);
}

/* the wheel steps a value either way and stops at its ends (SELECT steps
   it to the next, the first after the last); turned fast (notches > 1), a
   long range (Battery Capacity) takes several steps, up to a thirtieth of
   it */
static void setting_step(const struct settings_list *s, int dir, int notches)
{
    if (set_is(s, F_INT_SETTING))
    {
        int count = 1, val = 0;
        rb->get_setting_info_for_bar(s, 0, &count, &val);
        for (int i = MIN(notches, MAX(1, count / 30)); i > 0; i--)
            rb->panel_step_setting(s, dir);
    }
    else if (set_is(s, F_CHOICE_SETTING))
    {
        int *v = s->setting;
        int n = clampi(*v + dir, 0, s->choice_setting->count - 1);
        if (n == *v)
            return;
        *v = n;
        if (s->choice_setting->option_callback)
            s->choice_setting->option_callback(n);
    }
}

/* auto's hours only with auto, a theme's colours only with that theme */
static bool prow_wanted(const struct prow *p)
{
    const struct user_settings *gs = rb->global_settings;
    if (p->kind != P_SETTING)
        return true;
    if (p->off == offsetof(struct user_settings, shell_dark_from)
        || p->off == offsetof(struct user_settings, shell_light_from))
        return gs->shell_appearance == 2;
    if (p->off == offsetof(struct user_settings, shell_accent))
        return gs->shell_theme == TH_PLAT;
    if (p->off == offsetof(struct user_settings, shell_affiche_cw))
        return gs->shell_theme == TH_AFFICHE;
    if (p->off == offsetof(struct user_settings, shell_ludique_cw))
        return gs->shell_theme == TH_LUDIQUE;
#if BATTERY_CAPACITY_INC > 0
    if (p->off == offsetof(struct user_settings, battery_capacity))
        return big_batt;
#endif
    return true;
}

/* a panel opens with its first row selected: a settings category's, or
   Audio Effects over Sound's */
static void panel_open(struct column *n, const struct prow *src, int nsrc, struct pstate *ps)
{
    n->kind = K_PANEL;
    n->ps = ps;
    ps->src = src;
    ps->nsrc = nsrc;
    if (src == general_rows)
    {
        sector_t size, free;
        volume_size(IF_MV(0,) &size, &free);
        info_size_kib = size;
        info_free_kib = free;
    }
    n->count = 0;
    for (int i = 0; i < nsrc && n->count < PROWS_MAX; i++)
        if (prow_wanted(&src[i]))
            ps->rows[n->count++] = src[i];
    n->items = ps->items;
    for (int i = 0; i < n->count; i++)
    {
        rb->memset(&ps->items[i], 0, sizeof(ps->items[i]));
        ps->items[i].name = prow_label(&ps->rows[i]);
        ps->set[i] = ps->rows[i].kind != P_SETTING ? NULL : prow_setting(&ps->rows[i]);
    }
    int s = 0;
    while (s < n->count - 1 && ps->rows[s].kind == P_HEADER)
        s++;
    n->sel = n->open_row = s;
    n->pos = s * 256;
}

/* ---------- played / unplayed ---------- */
static void tick(void);

static void ep_write(int idx, bool played)
{
    rb->tagcache_update_numeric(idx, tag_playcount, played);
    rb->tagcache_update_numeric(idx, tag_lastelapsed, 0);
    rb->tagcache_update_numeric(idx, tag_lastoffset, 0);
}

static void col_place(struct column *c, int s)
{
    c->sel = c->open_row = s;
    c->pos = s * 256;
    tw_set(&c->open_tw, 256);
    c->close_row = -1;
}

/* a column of podcasts or books read again, its selection kept on its
   show, episode, book or chapter wherever that moved; failing that, on
   the same row */
static void load_keep(struct column *c)
{
    static char file[MAX_PATH];
    struct item *it = c->count ? &c->items[c->sel] : NULL;
    uint32_t key = it ? it->key : 0;
    int32_t seek = it ? it->seek : 0;
    bool ip = it && it->sort < 0;
    bool by_file = c->kind == K_EPISODES || c->kind == K_CHAPTERS;
    if (it && by_file)
        rb->strlcpy(file, it->file, sizeof(file));  /* the arena is rewritten */
    int s = c->sel;
    load_column(c);
    for (int i = 0; it && i < c->count; i++)
        if (by_file ? !rb->strcmp(c->items[i].file, file)
                      && (c->kind != K_CHAPTERS || c->items[i].seek == seek)
                    : c->items[i].key == key && (c->items[i].sort < 0) == ip)
        {
            s = i;
            break;
        }
    col_place(c, clampi(s, 0, MAX(c->count - 1, 0)));
}

/* the podcast columns read again */
static void pod_reload(void)
{
    struct column *c = &cols[depth];
    load_keep(c);
    if (depth > 0 && cols[depth - 1].kind == K_SHOWS)
    {
        load_keep(&cols[depth - 1]);
        header_for(depth - 1);
    }
    if (c->count)
        header_for(depth);
    else if (depth > 0 && np_open)
        depth--;                            /* under the sheet: no flight */
    else if (depth > 0)
        start_level(depth - 1, "back");     /* none left under way */
}

/* Mark Played: played, or unplayed again. The playing one plays on; the
   core leaves it no resume point when it ends. */
static void ep_set(int idx, const char *file, bool played)
{
    int m = ep_mark_find(idx);
    if (m < 0)
        m = ep_nmarks++ % EP_MARKS;
    ep_marks[m].idx = idx;
    ep_marks[m].played = played;
    ep_write(idx, played);
    toast_show(TK_DONE, TI_KIND, played ? "Marked as played" : "Marked as unplayed", NULL);
    struct mp3entry *cur = playing_id3();
    if (cur && !rb->strcasecmp(db_rel(cur->path), db_rel(file)))
        rb->tagtree_mark_played(played ? idx : -1);
    tick();
    scans_owed |= OWE_POD;      /* home's panel */
}

/* an episode's menu */
static void ep_toggle(void)
{
    struct column *c = &cols[depth];
    if (c->kind != K_EPISODES || c->count == 0)
        return;
    struct item *it = &c->items[c->sel];
    ep_set(it->idx, it->file, it->sort != EP_DONE);
    pod_reload();
}

/* an Up next row's episode: its database entry, -1 when the file is not
   an episode or not in the database; done says whether it counts as
   played. Its rows carry neither, the menu looks them up as it opens. */
static int ep_lookup(const char *file, bool *done)
{
    struct tagcache_search tcs;
    struct fwalk w;
    int idx = -1;
    if (!file || !is_episode(file) || !fw_begin(&w, FW_EP, &tcs, NULL))
        return -1;
    const char *rel = db_rel(file);
    while (fw_next(&w))
        if (!rb->strcasecmp(db_rel(tcs_buf), rel))
        {
            struct epinfo e;
            ep_read(&tcs, tcs_buf, playing_id3(), &e);
            *done = e.state == EP_DONE;
            idx = tcs.idx_id;
            break;
        }
    fw_end(&w);
    return idx;
}

/* the playing episode, home's panel's at once, as the walk would find
   it (ep_show's show and key, from the track's tags) */
static void pod_from_id3(const struct mp3entry *id3)
{
    pod.any = pod.in_prog = true;
    pod.left_min = (int)((MAX(0, (long)id3->length - (long)id3->elapsed) + 59999) / 60000);
    rb->strlcpy(pod.path, id3->path, sizeof(pod.path));
    rb->strlcpy(pod.ep, id3->title && id3->title[0] ? id3->title : leaf_name(id3->path),
                sizeof(pod.ep));
    if (id3->album && id3->album[0] && id3->album[0] != '<')
    {
        rb->strlcpy(pod.show, id3->album, sizeof(pod.show));
        pod.key = pod_key(name_key(pod.show), 1);
    }
    else
        pod.key = ep_untagged(id3->path, id3->artist, pod.show, sizeof(pod.show));
}

/* an episode starting, ending or stopping changes what the podcast lists
   and home's panel say: they read the database again. Called while the
   screen is still; music coming and going leaves them be. The walk
   waits out the buffering, up to a minute on device: home's panel takes
   the playing episode at once, and keeps the one stopped or left with
   the minutes it had left; a pause writes them to the boot file, for a
   restart to show. True when the screen changed. */
static bool pod_watch(void)
{
    static char last[MAX_PATH];
    static bool was_ep, primed;     /* the start read them already */
    static bool was_paused;
    static long left_ms;            /* the playing episode's, last seen */
    struct mp3entry *cur = playing_id3();
    const char *now = cur ? cur->path : "";
    bool is_ep = cur && is_episode(now);
    bool paused = rb->audio_status() & AUDIO_STATUS_PAUSE;
    if (primed && !rb->strcmp(now, last))
    {
        if (!is_ep)
            return false;
        left_ms = MAX(0, (long)cur->length - (long)cur->elapsed);
        if (paused != was_paused)
        {
            was_paused = paused;
            if (paused && !rb->strcasecmp(db_rel(now), db_rel(pod.path)))
            {
                pod.left_min = (int)((left_ms + 59999) / 60000);
                pp_mark();
            }
        }
        return false;
    }
    was_paused = paused;
    bool changed = false;
    if (was_ep && !rb->strcasecmp(db_rel(last), db_rel(pod.path)))
    {
        pod.in_prog = left_ms > 2000;   /* run out: played */
        pod.left_min = (int)((left_ms + 59999) / 60000);
        changed = true;
    }
    if (is_ep)
    {
        pod_from_id3(cur);
        left_ms = MAX(0, (long)cur->length - (long)cur->elapsed);
        changed = true;
    }
    if (changed)
        pp_mark();
    bool hit = primed && (was_ep || is_ep);
    primed = true;
    was_ep = is_ep;
    rb->strlcpy(last, now, sizeof(last));
    if (hit)
        scans_owed |= OWE_POD;
    return changed && home_on;
}

/* the books' columns read again */
static void book_reload(void)
{
    load_keep(&cols[depth]);
    if (depth > 0 && cols[0].kind == K_BOOKS)
    {
        load_keep(&cols[0]);
        header_for(0);
    }
    header_for(depth);
}

/* the playing file's book, home's panel's at once, as the walk would
   find it. The same book's next file takes its time out of the rest;
   another book's rest is the walk's to sum, its file alone until then */
static void bk_from_id3(const struct mp3entry *id3)
{
    long left = MAX(0, (long)id3->length - (long)id3->elapsed);
    uint32_t key = book_of(id3->path, id3_book_tag(id3), bk.title, sizeof(bk.title));
    bk.left_other = key == bk.key ? MAX(0, bk.left_other - left) : 0;
    bk.left_file = left;
    bk.key = key;
    bk.heard = true;
    bk.count = MAX(bk.count, 1);
    rb->strlcpy(bk.path, id3->path, sizeof(bk.path));
}

/* a book's file starting, ending or stopping: bcol follows the book
   playing, and the books' lists read the database again. Called while
   the screen is still. The walk waits out the buffering: home's panel
   takes the playing book at once, keeps the file stopped or left with
   its time left, and a pause writes it to the boot file. True when the
   screen changed. */
static bool book_watch(void)
{
    static char last[MAX_PATH];
    static bool was, primed, was_paused;
    static long left_ms;            /* the playing file's, last seen */
    struct mp3entry *cur = playing_id3();
    const char *now = cur ? cur->path : "";
    bool is = cur && is_book_file(now);
    bool paused = rb->audio_status() & AUDIO_STATUS_PAUSE;
    if (primed && !rb->strcmp(now, last))
    {
        if (!is)
            return false;
        left_ms = MAX(0, (long)cur->length - (long)cur->elapsed);
        if (paused != was_paused)
        {
            was_paused = paused;
            if (paused && !rb->strcasecmp(db_rel(now), db_rel(bk.path)))
            {
                bk.left_file = left_ms;
                pp_mark();
            }
        }
        return false;
    }
    was_paused = paused;
    bool changed = false;
    if (was && !rb->strcasecmp(db_rel(last), db_rel(bk.path)))
    {
        bk.left_file = left_ms;
        changed = true;
    }
    if (is)
    {
        bk_from_id3(cur);
        left_ms = bk.left_file;
        changed = true;
    }
    if (changed)
        pp_mark();
    bool hit = primed && (was || is);
    primed = true;
    was = is;
    rb->strlcpy(last, now, sizeof(last));
    if (hit || is)
        scans_owed |= OWE_BOOK;
    return changed && home_on;
}

/* between reads, the playing book's rows follow playback: its chapters'
   states, its time left. True when the screen changed. */
static bool book_live(void)
{
    struct mp3entry *cur = playing_id3();
    if (!cur || home_on || section != H_BOOKS || book_live_at(&bcol, cur) < 0)
        return false;
    struct column *c = &cols[depth];
    if (c->kind == K_CHAPTERS && c->show == bcol.show)
    {
        book_live_at(c, cur);
        header_for(depth);
        return true;
    }
    for (int i = 0; c->kind == K_BOOKS && i < c->count; i++)
        if (c->items[i].key == bcol.show)
        {
            c->items[i].len = clamp32(book_left(&bcol));
            c->items[i].sort = EP_PROG;
            return true;
        }
    return false;
}

/* the playing episode's row counts its minutes down, without reading the
   database: its second line moves to a buffer of its own. True when the
   screen changed. */
static bool pod_live(void)
{
    static char sub[96];
    struct column *c = &cols[depth];
    struct mp3entry *cur = playing_id3();
    if (!cur || home_on || section != H_PODCASTS || c->kind != K_EPISODES)
        return false;
    const char *path = db_rel(cur->path);
    for (int i = 0; i < c->count; i++)
    {
        struct item *it = &c->items[i];
        if (it->sort != EP_PROG || rb->strcasecmp(db_rel(it->file), path))
            continue;
        it->at = clamp32(cur->elapsed);
        int m = 0;
        const char *dot = rb->strstr(it->sub, "\xc2\xb7 ");     /* In Progress: whose */
        if (dot)
            m = MIN((int)(dot + 3 - it->sub), (int)sizeof(sub) - 1);
        char buf[96];
        rb->strlcpy(buf, it->sub, m + 1);
        rb->snprintf(buf + m, sizeof(buf) - m, "%ld min left",
                     (MAX(0, (long)cur->length - (long)cur->elapsed) + 59999) / 60000);
        if (!rb->strcmp(buf, it->sub))
            return true;        /* the bar moved */
        rb->strlcpy(sub, buf, sizeof(sub));
        it->sub = sub;
        it->sfit_w = -1;
        return true;
    }
    return false;
}

static void np_toggle(bool open);

/* the queue a launch plays: a playlist is the file itself, loaded as the
   core loads it, its rows are its tracks; else c's tracks, or its first */
static bool queue_build(int kind, const struct column *c, bool one)
{
    if (kind == LA_PLFILE)
    {
        static char dir[MAX_PATH];
        rb->strlcpy(dir, pl_file, sizeof(dir));
        char *sl = rb->strrchr(dir, '/');
        *sl = '\0';
        return queue_new(dir[0] ? dir : "/", sl + 1) != -1;
    }
    if (queue_new(NULL, NULL) != 0)
        return false;
    for (int i = 0; i < (one ? 1 : c->count); i++)
        if (!rc_prev(c, i))     /* Recent's queue row holds no track of its own */
            rb->playlist_insert_track(NULL, c->items[i].file, PLAYLIST_INSERT_LAST,
                                      false, false);
    rb->playlist_sync(NULL);
    return true;
}

static bool launch_waiting(void)
{
    return launch.phase == LP_ASKED || launch.phase == LP_SENT
        || launch.phase == LP_BUSY;
}

static void launch_cancel(void)
{
    launch.kind = LA_NONE;
    launch.phase = LP_IDLE;
    pend_on = false;
}

/* the launch asked for: the queue made, its track started. Both are
   synchronous (the fade out, the disk, the core's start: 660 ms seen). */
static void launch_do(void)
{
    if (queue_build(launch.kind, launch.c, launch.one))
    {
        rb->playlist_start(launch.idx, launch.el, launch.off);
        launch.phase = LP_RAN;
    }
    else
        launch.phase = LP_FAILED;
    launch.ran = *rb->current_tick | 1;
}

/* the covers' thread runs it, at the interface's priority: at its own
   the opening's frames would pass it over */
static bool launch_job(void)
{
    if (launch.phase != LP_SENT)
        return false;
    /* a database commit under way: starting the queue would wait it
       out here while the loop reads buttons too. The loop takes the
       launch back (launch_run), its wait showing the commit's toast */
    if (tagcache_commit_busy())
    {
        launch.phase = LP_ASKED;
        launch.seen = true;
        return false;
    }
    art_what = "the launch";
    launch.phase = LP_BUSY;
    unsigned long t0 = NOW_US();
    art_urgent(true);
    launch_do();                /* it leaves LP_RAN or LP_FAILED */
    art_urgent(false);
    launch_last_ms = (NOW_US() - t0) / 1000 + 1;
    launch_max_ms = MAX(launch_max_ms, launch_last_ms);
    return true;
}

/* the loop waits for a launch the covers' thread has: nothing reads the
   list's rows or the queue under it. Run here if that thread is gone. */
static void launch_settle(void)
{
    if (launch.phase == LP_BUSY && rb->thread_self() == art_tid)
        return;
    while (launch_waiting())
    {
        if (launch.phase == LP_ASKED || art_quit || !art_tid)
        {
            launch_do();    /* handed back, or no thread to wait for */
            break;
        }
        art_poke();
        rb->sleep(1);
    }
}

/* a launch whose queue could not be made: Now Playing closes on it */
static bool launch_fail(void)
{
    if (launch.phase != LP_FAILED)
        return false;
    bool reading = launch.kind == LA_PLFILE;
    launch_cancel();
    snd_req = 0;
    np_toggle(false);
    play_failed(reading);
    return true;
}

/* the launch done on return: ahead of a button that would find the queue
   it replaces, or for want of the covers' thread */
static void launch_run(void)
{
    if (launch_waiting())
    {
        if (launch.phase == LP_ASKED)
            launch_do();
        else
            launch_settle();
    }
    launch_fail();
}

/* the launch's track is the playing one, tags read: Now Playing shows
   the core's from here on. Or it never came (a file that would not
   play): the core's too. */
static bool pend_watch(void)
{
    if (!pend_on || !launch.ran)
        return false;
    struct mp3entry *id3 = playing_id3();
    if (!(id3 && id3->path[0] && !rb->strcasecmp(db_rel(id3->path), db_rel(pend_id3.path)))
        && !TIME_AFTER(*rb->current_tick, launch.ran + 3 * HZ))
        return false;
    launch_cancel();
    return true;
}

static void pend_str(char **dst, const char *s, char **buf, size_t *left)
{
    if (!s || !*left)
        return;
    size_t n = rb->strlcpy(*buf, s, *left) + 1;
    *dst = *buf;
    n = MIN(n, *left);
    *buf += n;
    *left -= n;
}

/* a launch's track as Now Playing shows it: the database's tags when its
   RAM copy finds the file (no disk in the press), else what its row
   shows */
static void pend_set(const struct item *it, bool pltrack, long el)
{
    static const struct { int tag; size_t field; } tags[] = {
        { tag_title, offsetof(struct mp3entry, title) },
        { tag_artist, offsetof(struct mp3entry, artist) },
        { tag_album, offsetof(struct mp3entry, album) },
        { tag_albumartist, offsetof(struct mp3entry, albumartist) },
    };
    struct tagcache_search tcs;
    rb->memset(&pend_id3, 0, sizeof(pend_id3));
    char *buf = pend_id3.id3v2buf;
    size_t left = sizeof(pend_id3.id3v2buf);
    bool ok = rb->tagcache_is_in_ram() && tagcache_find_index(&tcs, it->file);
    if (ok)
    {
        for (unsigned i = 0; i < ARRAYLEN(tags); i++)
            if (entry_tag(&tcs, tags[i].tag, sub_buf, sizeof(sub_buf)))
                pend_str((char **)((char *)&pend_id3 + tags[i].field), sub_buf, &buf, &left);
        pend_id3.length = MAX(0, rb->tagcache_get_numeric(&tcs, tag_length));
        rb->tagcache_search_finish(&tcs);
    }
    else
    {
        pend_str(&pend_id3.title, it->name, &buf, &left);
        if (pltrack)
            pend_str(&pend_id3.artist, it->sub, &buf, &left);
    }
    rb->strlcpy(pend_id3.path, it->file, sizeof(pend_id3.path));
    pend_id3.elapsed = el;
    track_cover(&pend_id3, &pend_key, &pend_show);
    /* a playlist's row has its cover's key, by album or by folder */
    if (!ok && pltrack && it->key)
        pend_key = it->key;
    pend_on = true;
}

/* a press launches a queue: Now Playing opens at once on its track, the
   queue is made and started under its opening (launch_job) */
static void launch_ask(int kind, const struct column *c, bool one, const struct item *it,
                       int idx, long el, long off)
{
    launch.kind = kind;
    launch.c = c;
    launch.one = one;
    launch.idx = idx;
    launch.el = el;
    launch.off = off;
    launch.ran = 0;
    launch.phase = art_tid && !art_quit && !tagcache_commit_busy()
                 ? LP_SENT : LP_ASKED;
    launch.seen = launch.phase != LP_SENT;
    pend_set(it, kind == LA_PLFILE, el);
    snd_arm('l');
    art_poke();
    art_rides = false;      /* the cover flies in, it does not ride */
    art_fly = art_fly_ok();
    scene_capture();
    np_open = true;
    np_quick = false;
    seek_cancel();
    q_open = false;
    qm_reset();
    vol_shown = false;
    go(TK_PLAY, "play");
}

/* chapter k of bcol's book, from where it was left when it is under
   way, else from its start. In the file playing that is a seek;
   otherwise the book becomes the playlist, Now Playing opening over the
   list when anim */
static void book_start(int k, bool anim)
{
    const struct item *it = &bcol.items[k];
    struct mp3entry *cur = playing_id3();
    bool in_file = it->seek >= 0;
    long el = (it->sort == EP_PROG ? it->at : 0) + (in_file ? it->seek : 0);
    if (in_file && cur && !rb->strcasecmp(db_rel(cur->path), db_rel(it->file)))
    {
        rb->audio_pre_ff_rewind();
        rb->audio_ff_rewind(el);
        if (anim)
            np_toggle(true);
        return;
    }
    if (in_file && !el)
        el = 1;     /* from its start, not where the core would resume it */
    if (anim)
    {
        launch_ask(LA_BOOK, &bcol, in_file, it, in_file ? 0 : k, el, 0);
        return;
    }
    launch_cancel();
    if (!queue_build(LA_BOOK, &bcol, in_file))
    {
        play_failed(false);
        return;
    }
    rb->playlist_start(in_file ? 0 : k, el, 0);
}

/* SELECT on a book: on with it. The chapter heard last when it is
   under way, else the one after it; from the start once all are
   heard. Playing already: Now Playing. */
static void book_resume(void)
{
    struct column *c = &cols[depth];
    const struct item *it = &c->items[c->sel];
    struct mp3entry *cur = playing_id3();
    if (bcol.show == it->key && book_live_at(&bcol, cur) >= 0)
    {
        np_toggle(true);
        return;
    }
    bcol_load(it->key);
    if (!bcol.count)
        return;
    int k = 0;
    if (bcol.items[0].seek >= 0)
    {
        while (k < bcol.count && bcol.items[k].sort != EP_PROG)
            k++;
    }
    else
    {
        int last = -1;
        for (int i = 0; i < bcol.count; i++)
            if (bcol.items[i].idx != INT32_MIN
                && (last < 0 || bcol.items[i].idx > bcol.items[last].idx))
                last = i;
        k = last < 0 ? 0 : bcol.items[last].sort == EP_PROG ? last : last + 1;
    }
    book_start(k < bcol.count ? k : 0, true);
}

/* what row k of an artists', genres' or albums' list stands for, as the
   filters of the list one level down; an album's under an artist, only
   that artist's */
static void cat_filters(const struct column *c, int k, struct column *n)
{
    n->filt_tag[0] = c->kind == K_ARTISTS ? tag_virt_canonicalartist
                   : c->kind == K_GENRES ? tag_genre : tag_album;
    n->filt_seek[0] = c->items[k].seek;
    n->nfilt = 1;
    n->gpat = c->kind == K_GENRES ? c->items[k].file : NULL;
    if (c->kind == K_ALBUMS && c->nfilt && c->filt_tag[0] == tag_virt_canonicalartist)
    {
        n->filt_tag[1] = tag_virt_canonicalartist;
        n->filt_seek[1] = c->filt_seek[0];
        n->nfilt = 2;
    }
}

/* a playlist's file, from its row: the name, a NUL, the extension */
static void pl_path(const struct item *it, char *buf, size_t n)
{
    const char *pd = pl_dir();
    rb->snprintf(buf, n, "%s%s%s.%s", pd, pd[rb->strlen(pd) - 1] == '/' ? "" : "/",
                 it->name, it->name + rb->strlen(it->name) + 1);
}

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
static void langs_open(void)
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
static void lang_pick(const struct column *c)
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

static void np_resume_open(void);
static void menu_reset(struct column *m, struct item *buf);
static void menu_add(struct column *m, int act, const char *name);

/* the previous queue takes the place of the one in place, which becomes
   the previous one when it played music; it resumes where it stood once
   Now Playing has opened */
static void pq_play(void)
{
    struct pqinfo prev, cur;
    if (!pq_read(&prev))
        return;
    bool keep = pq_capture(&cur);
    if (rb->audio_status())
        rb->audio_stop();
    bool ok;
    if (keep)
    {
        rb->remove(PQ_TMP);
        ok = rb->rename(PLAYLIST_CONTROL_FILE, PQ_TMP) == 0
             && rb->rename(PQ_FILE, PLAYLIST_CONTROL_FILE) == 0
             && rb->rename(PQ_TMP, PQ_FILE) == 0
             && pq_write(&cur);
    }
    else
    {
        rb->remove(PLAYLIST_CONTROL_FILE);
        ok = rb->rename(PQ_FILE, PLAYLIST_CONTROL_FILE) == 0;
        rb->remove(PQ_INFO);
    }
    /* the core resumes the playlist at the status' index */
    struct system_status *gs = rb->global_status;
    gs->resume_index = prev.index;
    gs->resume_crc32 = prev.crc;
    gs->resume_elapsed = prev.elapsed;
    gs->resume_offset = prev.offset;
    if (!ok || rb->playlist_resume() == -1)
    {
        play_failed(true);
        return;
    }
    resume_ok = false;
    np_resume_open();
    /* Recent under Now Playing: the queue that was playing is the
       previous one now */
    recent_sync();
}

/* SELECT on the previous queue: asked first when a queue plays */
static void pq_select(void)
{
    if (!playing_id3())
    {
        pq_play();
        return;
    }
    struct column *m = &cols[depth + 1];
    menu_reset(m, menu_items);
    m->ar = &arenas[depth + 1];
    menu_add(m, MA_CANCEL, "Cancel");
    menu_add(m, MA_PREVQ_OK, "Switch Queues");
    header_for(depth + 1);
    tick();
    start_level(depth + 1, "menu");
}

/* Add Tracks: row k of the tracks at level d checked, or not any more */
static bool at_check(const struct column *c, int k, int d, bool on)
{
    const char *file = c->items[k].file;
    int i = at_find(file);
    if (!on)
    {
        if (i >= 0)
        {
            at_drop(i);
            at_pack();
        }
        return true;
    }
    if (!at_add(file))
    {
        toast_show(TK_ERROR, TI_KIND, "Too many tracks", NULL);
        return false;
    }
    addt.last = k;
    addt.last_d = d;
    addt.last_up = cols[d - 1].sel;
    return true;
}

/* the track checked last, when it is one of the list at level d */
static int at_last(int d)
{
    return addt.last_d == d && addt.last_up == cols[d - 1].sel ? addt.last : -1;
}

/* Add Tracks, from a playlist's menu or from the row of an empty one: the
   library takes the browser's place, the playlist is kept by name */
static void addt_open(void)
{
    const struct column *c = &cols[cols[depth].kind == K_MENU ? depth - 1 : depth];
    if (c->kind == K_PLAYLISTS)
    {
        pl_path(&c->items[c->sel], addt.pl, sizeof(addt.pl));
        rb->strlcpy(addt.name, c->items[c->sel].name, sizeof(addt.name));
    }
    else
    {
        rb->strlcpy(addt.pl, pl_file, sizeof(addt.pl));
        rb->strlcpy(addt.name, cols[0].items[cols[0].sel].name, sizeof(addt.name));
    }
    scene_capture();
    plf_stop();
    psel.on = false;
    arenas[1].size -= PLTRACKS_MEM;
    addt.e = (struct asel *)(void *)(arenas[1].base + arenas[1].size);
    addt.n = 0;
    addt.str_used = 0;
    addt.last = -1;
    rb->memset(addt.cnt, 0, sizeof(addt.cnt));
    at_index();
    addt.on = true;
    reset_column(&cols[0], 0);
    cols[0].kind = K_ROOT;
    cols[0].items = root_items;
    cols[0].count = ARRAYLEN(root_items);
    section = H_MUSIC;
    depth = 0;
    header_for(0);
    tick();
    go(TK_ADDT_OPEN, "add tracks");
}

static void enter(void)
{
    struct column *c = &cols[depth];
    if (c->count == 0)
        return;
    if (c->kind == K_LANGS)
    {
        lang_pick(c);
        return;
    }
    if (rc_prev(c, c->sel))
    {
        if (!addt.on)
            pq_select();
        return;
    }
    if (c->kind == K_PLTRACKS && c->items[c->sel].sort == PT_ADD)
    {
        addt_open();
        return;
    }
    /* rows that are checked: SELECT checks */
    if (c->kind == K_PLTRACKS && psel.on)
    {
        psel_set(c->sel, !psel_has(c->sel));
        tick();
        header_for(depth);
        return;
    }
    if (c->kind == K_TRACKS && addt.on)
    {
        at_check(c, c->sel, depth, at_find(c->items[c->sel].file) < 0);
        tick();
        hdr_all();
        return;
    }
    if (c->kind == K_CHAPTERS)
    {
        bcol_copy(c);
        if (c->sel < bcol.count)
            book_start(c->sel, true);
        return;
    }
    if (c->kind == K_TRACKS || c->kind == K_EPISODES || c->kind == K_PLTRACKS)
    {
        /* the track playing: Now Playing, the queue left alone */
        struct mp3entry *cur = playing_id3();
        const char *file = c->items[c->sel].file;
        if (cur && file && !rb->strcasecmp(db_rel(cur->path), db_rel(file)))
        {
            np_toggle(true);
            return;
        }
        /* play the list from here. An episode under way resumes from
           its saved spot, as its row promises; handed over with the
           start, the buffering begins at the right byte */
        long el = 0, off = 0;
        if (c->kind == K_EPISODES && c->items[c->sel].sort == EP_PROG)
            ep_spot(c->items[c->sel].idx, &el, &off);
        /* Recent's queue row is no track: the ones under it start one
           lower in the queue made of them */
        int idx = c->sel - (c->count && rc_prev(c, 0) ? 1 : 0);
        launch_ask(c->kind == K_PLTRACKS ? LA_PLFILE : LA_LIST, c, false,
                   &c->items[c->sel], idx, el, off);
        return;
    }
    if (c->kind == K_PLAYLISTS && c->items[c->sel].sort == PL_NEW)
    {
        pl_new_open();
        return;
    }
    if (c->kind == K_PLAYLISTS && c->pick)
    {
        pick_add(&c->items[c->sel]);
        return;
    }
    if (depth >= MAX_LEVELS - 1)
        return;
    struct item *it = &c->items[c->sel];
    struct column *n = &cols[depth + 1];
    reset_column(n, depth + 1);

    if (c->kind == K_SETS)
    {
        panel_open(n, pcats[c->sel].rows, pcats[c->sel].n, &pst[0]);
        header_for(depth + 1);
        start_level(depth + 1, "enter");
        return;
    }
    if (c->kind == K_ROOT)
    {
        static const enum colkind next[] = { K_ARTISTS, K_ALBUMS, K_GENRES, K_TRACKS };
        n->kind = next[c->sel];
        n->recent = c->sel == 3;
    }
    else if (c->kind == K_PLAYLISTS)
    {
        n->kind = K_PLTRACKS;
        pl_path(it, pl_file, sizeof(pl_file));
    }
    else if (c->kind == K_BOOKS)
    {
        n->kind = K_CHAPTERS;
        n->show = it->key;
        rb->strlcpy(pod_art_path, it->file, sizeof(pod_art_path));
    }
    else if (c->kind == K_SHOWS)
    {
        n->kind = K_EPISODES;
        n->show = it->sort < 0 ? 0 : it->key;
        if (it->file)
            rb->strlcpy(pod_art_path, it->file, sizeof(pod_art_path));
    }
    else if (c->kind == K_ARTISTS || c->kind == K_GENRES || c->kind == K_ALBUMS)
    {
        /* an artist's albums; a genre's or an album's tracks */
        n->kind = c->kind == K_ARTISTS ? K_ALBUMS : K_TRACKS;
        cat_filters(c, c->sel, n);
    }
    else
        return;

    unsigned long t0 = NOW_US();
    if (!load_column(n))
    {
        if (!n->recent)
            return;
        reset_column(n, depth + 1);
        n->kind = K_SOON;
        soon_ctx = "Nothing played yet";
        soon_count = "Tracks you play show here";
    }
    unsigned long load_ms = (NOW_US() - t0) / 1000;
    header_for(depth + 1);
    start_level(depth + 1, "enter");
    static char what[16];
    rb->snprintf(what, sizeof(what), "enter %lums", load_ms);
    session_mark(what);
}

/* the wheel clicks on the piezo, like the hardware button does, unless
   Wheel Clicks is off */
static void tick(void)
{
#if defined(HAVE_HARDWARE_CLICK) && !defined(SIMULATOR)
    if (rb->global_settings->keyclick_hardware)
        rb->piezo_button_beep(false, false);
#endif
}

static void move_sel(struct column *c, int dir)
{
    int s = c->sel;
    do
        s += dir;
    while (s >= 0 && s < c->count && row_is_header(c, s));
    if (s < 0 || s >= c->count)
        return;
    if (c->sel != s)
    {
        if (!cur_sess)
            session_mark("scroll");
        tick();
    }
    select_row(c, s);
}

/* ---------- context menus: building, acting ---------- */
static void menu_reset(struct column *m, struct item *buf)
{
    rb->memset(m, 0, sizeof(*m));
    m->kind = K_MENU;
    m->items = buf;
    m->close_row = -1;
    tw_set(&m->open_tw, 256);
}

static void menu_add(struct column *m, int act, const char *name)
{
    struct item *it = &m->items[m->count++];
    rb->memset(it, 0, sizeof(*it));
    it->name = name;
    it->sort = act;
}

/* what can't be undone is asked first: the menu m turns into the question,
   Cancel first and under the box, the act named under it. Cancel's
   action is MA_CANCEL, back to the list. */
static void menu_confirm(struct column *m, struct arena *ar, int act, const char *name)
{
    menu_reset(m, menu_items);
    m->ar = ar;
    menu_add(m, MA_CANCEL, "Cancel");
    menu_add(m, act, name);
    tick();
}

/* ---------- Add Tracks: checking by the row, leaving ---------- */
static const char *at_label(void)
{
    static char buf[24];
    rb->snprintf(buf, sizeof(buf), "Add %d Track%s", addt.n, addt.n == 1 ? "" : "s");
    return buf;
}

/* row k of the list at level d, which holds tracks: all of them checked,
   or none any more. Read in the next level's memory. */
static void at_group(const struct column *c, int k, int d, bool on)
{
    struct column t;
    rb->memset(&t, 0, sizeof(t));
    t.kind = K_TRACKS;
    t.ar = &arenas[d + 1];
    cat_filters(c, k, &t);
    if (!load_column(&t))
        return;
    if (!on)
    {
        for (int i = 0; i < t.count; i++)
            at_drop(at_find(t.items[i].file));
        at_pack();
        return;
    }
    for (int i = 0; i < t.count; i++)
        if (!at_add(t.items[i].file))
        {
            toast_show(TK_ERROR, TI_KIND, "Too many tracks", NULL);
            break;
        }
}

/* done: the tracks checked go to the playlist, or nowhere; the browser is
   on the playlist's tracks again */
static void addt_close(bool add)
{
    int dup = 0, n = 0;
    scene_capture();
    /* the captured nodes read the live columns and headers, which the
       playlist's state is about to take back. From the root or its exit
       menu, park the picker's in the top levels, which neither state
       touches, and point the scene there (the title is its own,
       title.d < 0): the picker leaves to the right, whole. Deeper, the
       top levels are in use: the standard way back, paired. */
    bool sym = depth <= 1;
    if (sym)
    {
        cols[MAX_LEVELS - 1] = cols[0];
        hdrs[MAX_LEVELS - 1] = hdrs[0];
        if (depth == 1)
        {
            cols[MAX_LEVELS - 2] = cols[1];
            hdrs[MAX_LEVELS - 2] = hdrs[1];
        }
        for (int i = 0; i < n_a; i++)
        {
            struct node *p = &sc_a[i];
            if (p->id == NID(ND_LIST, 0))
                p->list.col = MAX_LEVELS - 1;
            else if (p->id == NID(ND_LIST, 1))
                p->list.col = MAX_LEVELS - 2;
            else if (p->id == NID(ND_HDR, 0))
                p->hdr.d = MAX_LEVELS - 1;
            else if (p->id == NID(ND_HDR, 1))
                p->hdr.d = MAX_LEVELS - 2;
            else if (p->id == NID(ND_HDR, HDR_COUNT))
                p->hdr.d = MAX_LEVELS - 1 - p->hdr.d;
            else if (NKIND(p->id) == ND_TITLE)
                p->title.d = -1;
        }
    }
    if (add)
        n = pl_append(addt.pl, addt.n, at_file, &dup);
    addt.on = false;
    arenas[1].size += PLTRACKS_MEM;
    section = H_PLAYLISTS;
    struct column *c = &cols[0], *t = &cols[1];
    reset_column(c, 0);
    c->kind = K_PLAYLISTS;
    load_column(c);
    for (int i = 0; i < c->count; i++)
        if (c->items[i].sort != PL_NEW && !rb->strcmp(c->items[i].name, addt.name))
            col_place(c, i);
    reset_column(t, 1);
    t->kind = K_PLTRACKS;
    rb->strlcpy(pl_file, addt.pl, sizeof(pl_file));
    depth = load_column(t) ? 1 : 0;
    hdr_all();
    n_playlists = pl_count();
    if (add)
        added_toast(n, dup, addt.name);
    tick();
    go(sym ? TK_ADDT_CLOSE : TK_OUT, "add tracks done");
}

/* what becomes of the tracks checked: added, looked through, or dropped */
static void addt_menu(struct column *m)
{
    menu_reset(m, menu_items);
    m->ar = &arenas[1];
    menu_add(m, MA_ADDT_OK, at_label());
    menu_add(m, MA_REVIEW, "Review Selection");
    menu_add(m, MA_ADDT_DROP, "Discard Selection");
}

/* MENU on the library: with tracks checked, what becomes of them is asked
   in a menu; MENU again goes on checking */
static void addt_leave(void)
{
    if (!addt.n)
    {
        addt_close(false);
        return;
    }
    addt_menu(&cols[1]);
    header_for(1);
    tick();
    start_level(1, "menu");
}

/* MENU on the selection reviewed: back to the menu it opened from, its
   count as the rows left it; with nothing checked any more there is
   nothing to decide, and the library comes back */
static void at_review_back(void)
{
    if (!addt.n)
    {
        start_level(0, "back");
        return;
    }
    addt_menu(&cols[1]);
    header_for(1);
    start_level(1, "back");
}

/* the lists a long SELECT opens a menu on */
static bool menu_on(enum colkind k)
{
    return k == K_ARTISTS || k == K_ALBUMS || k == K_GENRES || k == K_TRACKS
           || k == K_PLTRACKS || k == K_PLAYLISTS || k == K_EPISODES || k == K_BOOKS
           || k == K_CHAPTERS || k == K_SHOWS;
}

/* Play Next and Queue add to what plays: there has to be something */
static bool can_queue(void)
{
    return rb->audio_status() & AUDIO_STATUS_PLAY;
}

static void menu_open(void)
{
    struct column *c = &cols[depth];
    if (!c->count || depth >= MAX_LEVELS - 1)
        return;
    const struct item *it = &c->items[c->sel];
    if ((c->kind == K_PLAYLISTS && (it->sort == PL_NEW || c->pick))
        || rc_prev(c, c->sel)
        || (c->kind == K_PLTRACKS && it->sort == PT_ADD)
        || (c->kind == K_SHOWS && it->sort < 0))     /* In Progress: not a show */
        return;
    struct column *m = &cols[depth + 1];
    menu_reset(m, menu_items);
    m->ar = &arenas[depth + 1];
    if (addt.on)
    {
        /* Add Tracks: what is checked, then the way out with it */
        int ck = row_check(c, c->sel), last = at_last(depth);
        /* a row that holds part of its tracks goes both ways */
        if (ck != CK_ON)
            menu_add(m, MA_SELECT, "Select");
        if (ck != CK_OFF)
            menu_add(m, MA_DESELECT, "Deselect");
        if (c->kind == K_TRACKS)
        {
            /* a range ends on a row that is not checked, and begins on
               the track checked last, if it still is */
            if (ck != CK_ON && last >= 0 && last != c->sel
                && row_check(c, last) == CK_ON)
                menu_add(m, MA_SELTO, "Select to Here");
            menu_add(m, MA_SELALL, "Select All");
        }
        if (addt.n)
        {
            menu_add(m, MA_SEP, "");
            menu_add(m, MA_ADDT_OK, at_label());
        }
    }
    else if (c->kind == K_PLTRACKS && psel.on)
    {
        /* the rows checked: the row itself, more of them, then what the
           menu of one does */
        bool all = psel.n == c->count, on = psel_has(c->sel);
        menu_add(m, on ? MA_DESELECT : MA_SELECT, on ? "Deselect" : "Select");
        if (!on && psel.n && psel.last != c->sel && psel_has(psel.last))
            menu_add(m, MA_SELTO, "Select to Here");
        menu_add(m, all ? MA_SELNONE : MA_SELALL, all ? "Deselect All" : "Select All");
        if (psel.n)
        {
            menu_add(m, MA_SEP, "");
            if (!all)
                menu_add(m, MA_PLMOVE, "Move");
            menu_add(m, MA_PLREMOVE, "Remove from Playlist");
            menu_add(m, MA_ADDPL, "Add to Playlist");
            if (can_queue())
            {
                menu_add(m, MA_SEP, "");
                menu_add(m, MA_NEXT, "Play Next");
                menu_add(m, MA_QUEUE, "Queue");
            }
        }
    }
    else if (c->kind == K_BOOKS)
    {
        menu_add(m, MA_CHAPTERS, "Chapters");
        menu_add(m, MA_FINISHED, it->sort == EP_DONE ? "Mark Unfinished" : "Mark Finished");
    }
    else if (c->kind == K_CHAPTERS)
        menu_add(m, MA_INFO, "Chapter Info");
    else if (c->kind == K_SHOWS)
    {
        menu_add(m, MA_SHOW_PLAYED, "Mark All Played");
        menu_add(m, MA_SHOW_UNPLAYED, "Mark All Unplayed");
    }
    else
    {
        if (c->kind == K_EPISODES)
        {
            menu_add(m, MA_PLAYED, it->sort == EP_DONE ? "Mark Unplayed" : "Mark Played");
            if (can_queue())
                menu_add(m, MA_SEP, "");
        }
        if (can_queue())
        {
            menu_add(m, MA_NEXT, "Play Next");
            menu_add(m, MA_QUEUE, "Queue");
        }
        if (c->kind == K_PLAYLISTS)
        {
            if (m->count)
                menu_add(m, MA_SEP, "");
            menu_add(m, MA_ADDT, "Add Tracks");
            menu_add(m, MA_ADDPL, "Add to Playlist");
            menu_add(m, MA_RENAME, "Rename");
            if (c->count > 2)
                menu_add(m, MA_PLMOVE, "Move");     /* among two at least */
            menu_add(m, MA_DELETE, "Delete");
        }
        else if (c->kind == K_PLTRACKS)
        {
            if (m->count)
                menu_add(m, MA_SEP, "");
            menu_add(m, MA_SELECT, "Select");
            if (c->count > 1)
                menu_add(m, MA_PLMOVE, "Move");
            menu_add(m, MA_PLREMOVE, "Remove from Playlist");
            menu_add(m, MA_ADDPL, "Add to Playlist");
        }
        else if (c->kind != K_EPISODES)
            menu_add(m, MA_ADDPL, "Add to Playlist");
        if (c->kind == K_TRACKS || c->kind == K_PLTRACKS)
            menu_add(m, MA_INFO, "Track Info");
        else if (c->kind == K_ALBUMS)
            menu_add(m, MA_INFO, "Album Info");
    }
    if (!m->count)
        return;         /* nothing playing, nothing to do with an artist */
    header_for(depth + 1);
    tick();
    start_level(depth + 1, "menu");
}

/* row k's tracks after the one playing (next), or after those added
   before; how many went in */
static int menu_enqueue(const struct column *c, int k, bool next)
{
    const struct item *it = &c->items[k];
    int pos = next ? PLAYLIST_INSERT_FIRST : PLAYLIST_INSERT;
    if (c->kind == K_PLTRACKS && psel.on)
    {
        /* the rows checked, as the list orders them */
        int n = 0;
        for (int i = 0; i < c->count; i++)
            if (psel_has(i) && c->items[i].file)
                n += rb->playlist_insert_track(NULL, c->items[i].file,
                                               n ? PLAYLIST_INSERT : pos, false, false) >= 0;
        rb->playlist_sync(NULL);
        return n;
    }
    if (c->kind == K_PLAYLISTS)
    {
        static char path[MAX_PATH];
        pl_path(it, path, sizeof(path));
        return rb->playlist_insert_playlist(NULL, path, pos, false) >= 0;
    }
    if (c->kind == K_TRACKS || c->kind == K_PLTRACKS || c->kind == K_EPISODES)
        return it->file && rb->playlist_insert_track(NULL, it->file, pos, false, true) >= 0;
    /* an artist, an album, a genre: its tracks as its list orders them, in
       the arena of the level the menu holds */
    struct column t;
    rb->memset(&t, 0, sizeof(t));
    t.kind = K_TRACKS;
    t.ar = &arenas[depth];
    cat_filters(c, k, &t);
    if (!load_column(&t))
        return 0;
    int n = 0;
    for (int i = 0; i < t.count; i++)
        n += rb->playlist_insert_track(NULL, t.items[i].file, n ? PLAYLIST_INSERT : pos,
                                       false, false) >= 0;
    rb->playlist_sync(NULL);
    return n;
}

/* a book's files all played, or none: as for an episode, marks stand in
   until the database has taken the writes */
static void book_mark(const struct item *bk_it, bool done)
{
    struct tagcache_search tcs;
    struct fwalk w;
    if (!fw_begin(&w, FW_BOOK, &tcs, NULL))
        return;
    while (fw_next(&w))
    {
        if (entry_book(&tcs, tcs_buf, fn_buf, sizeof(fn_buf)) != bk_it->key)
            continue;
        int m = ep_mark_find(tcs.idx_id);
        if (m < 0)
            m = ep_nmarks++ % EP_MARKS;
        ep_marks[m].idx = tcs.idx_id;
        ep_marks[m].played = done;
        ep_write(tcs.idx_id, done);
    }
    fw_end(&w);
    toast_show(TK_DONE, TI_KIND, done ? "Marked as finished" : "Marked as unfinished", NULL);
}

/* a show's episodes all played, or none, as Mark Played does each */
static void show_mark(uint32_t key, bool played)
{
    struct tagcache_search tcs;
    struct fwalk w;
    struct mp3entry *cur = playing_id3();
    if (!fw_begin(&w, FW_EP, &tcs, NULL))
        return;
    while (fw_next(&w))
    {
        if (ep_show(&tcs, tcs_buf, sub_buf, sizeof(sub_buf)) != key)
            continue;
        int m = ep_mark_find(tcs.idx_id);
        if (m < 0)
            m = ep_nmarks++ % EP_MARKS;
        ep_marks[m].idx = tcs.idx_id;
        ep_marks[m].played = played;
        ep_write(tcs.idx_id, played);
        if (cur && !rb->strcasecmp(db_rel(cur->path), db_rel(tcs_buf)))
            rb->tagtree_mark_played(played ? tcs.idx_id : -1);
    }
    fw_end(&w);
    toast_show(TK_DONE, TI_KIND, played ? "Marked as played" : "Marked as unplayed", NULL);
    scans_owed |= OWE_POD;      /* home's panel */
}

static void lib_rebuild(void);
static void menu_act(void)
{
    struct column *m = &cols[depth];
    struct column *c = &cols[depth - 1];
    int k = c->sel;
    switch (m->items[m->sel].sort)
    {
        case MA_NEXT:
        case MA_QUEUE:
        {
            bool next = m->items[m->sel].sort == MA_NEXT;
            bool sel = c->kind == K_PLTRACKS && psel.on;
            char what[24];
            int n = menu_enqueue(c, k, next);
            rb->snprintf(what, sizeof(what), "%d track%s", n, n == 1 ? "" : "s");
            if (n > 0)
                toast_show(TK_DONE, TI_KIND, next ? "Playing next" : "Queued",
                           sel ? what : c->items[k].name);
            start_level(depth - 1, "back");
            if (sel)
                psel_end();
            break;
        }
        case MA_SELECT:
        case MA_DESELECT:
        {
            /* the row checked, or not any more: a track on its own, the
               tracks a row holds, a playlist's track once Select began;
               on a playlist's track it begins the selection with it */
            bool on = m->items[m->sel].sort == MA_SELECT;
            start_level(depth - 1, "back");
            if (addt.on && c->kind == K_TRACKS)
                at_check(c, k, depth, on);
            else if (addt.on)
                at_group(c, k, depth, on);
            else if (psel.on)
                psel_set(k, on);
            else
                psel_start(k);
            tick();
            hdr_all();
            break;
        }
        case MA_SELTO:
        case MA_SELALL:
        case MA_SELNONE:
        {
            int act = m->items[m->sel].sort;
            int from = act != MA_SELTO ? 0 : addt.on ? at_last(depth - 1) : psel.last;
            int to = act != MA_SELTO ? c->count - 1 : k;
            start_level(depth - 1, "back");
            for (int i = MIN(from, to); i <= MAX(from, to); i++)
            {
                if (rc_prev(c, i))
                    continue;
                if (!addt.on)
                    psel_set(i, act != MA_SELNONE);
                else if (!at_check(c, i, depth, true))
                    break;
            }
            if (!addt.on)
                psel.last = k;
            tick();
            hdr_all();
            break;
        }
        case MA_ADDT:
            addt_open();
            break;
        case MA_ADDT_OK:
        case MA_ADDT_DROP_OK:
            addt_close(m->items[m->sel].sort == MA_ADDT_OK);
            break;
        case MA_ADDT_DROP:
            /* what is checked is lost: asked first */
            menu_confirm(m, &arenas[depth], MA_ADDT_DROP_OK, "Discard Selection");
            break;
        case MA_REVIEW:
        {
            /* the tracks checked, one level deeper: the menu stays under
               it, rebuilt on the way back */
            struct column *n = &cols[depth + 1];
            reset_column(n, depth + 1);
            n->kind = K_TRACKS;
            n->review = true;
            if (!load_review(n))
                break;
            header_for(depth + 1);
            start_level(depth + 1, "enter");
            break;
        }
        case MA_INFO:
            info_open(c, k);
            break;
        case MA_PLAYED:
            start_level(depth - 1, "back");
            ep_toggle();
            break;
        case MA_FINISHED:
        {
            bool done = c->items[k].sort != EP_DONE;
            start_level(depth - 1, "back");
            book_mark(&c->items[k], done);
            tick();
            book_reload();
            scans_owed |= OWE_BOOK;     /* home's panel */
            break;
        }
        case MA_ADDPL:
            pick_open();
            break;
        case MA_RENAME:
            pl_rename_open();
            break;
        case MA_PLMOVE:
            start_level(depth - 1, "back");
            if (c->kind == K_PLTRACKS && psel.on)
                grp_lift();
            else
                lift_start(&cols[depth], cols[depth].kind == K_PLAYLISTS, NULL);
            tick();
            break;
        case MA_DELETE:
            menu_confirm(m, &arenas[depth], MA_DELETE_OK, "Delete Playlist");
            break;
        case MA_PLREMOVE:
        {
            static char what[24];
            rb->snprintf(what, sizeof(what), "Remove %d Track%s", psel.n, psel.n == 1 ? "" : "s");
            menu_confirm(m, &arenas[depth], MA_PLREMOVE_OK,
                         psel.on ? what : "Remove from Playlist");
            break;
        }
        case MA_CANCEL:
            /* the picker's question goes back to its menu, which is the
               level it was asked on */
            if (at_exit(depth))
            {
                addt_menu(m);
                tick();
            }
            else
                start_level(depth - 1, "back");
            break;
        case MA_REBUILD_OK:
            start_level(depth - 1, "back");
            lib_rebuild();
            break;
        case MA_PLREMOVE_OK:
            pl_track_remove();
            break;
        case MA_SHOW_PLAYED:
            menu_confirm(m, &arenas[depth], MA_SHOW_PLAYED_OK, "Mark All Played");
            break;
        case MA_SHOW_UNPLAYED:
            menu_confirm(m, &arenas[depth], MA_SHOW_UNPLAYED_OK, "Mark All Unplayed");
            break;
        case MA_SHOW_PLAYED_OK:
        case MA_SHOW_UNPLAYED_OK:
        {
            bool played = m->items[m->sel].sort == MA_SHOW_PLAYED_OK;
            start_level(depth - 1, "back");
            show_mark(c->items[k].key, played);
            tick();
            load_keep(&cols[depth]);
            header_for(depth);
            break;
        }
        case MA_DELETE_OK:
            pl_delete();
            break;
        case MA_PREVQ_OK:
            /* Now Playing opens from the question on screen */
            scene_capture();
            cap_held = true;
            depth--;
            pq_play();
            cap_held = false;
            break;
        case MA_CHAPTERS:
            /* the chapters take the menu's place: the flight starts from
               the menu on screen */
            scene_capture();
            cap_held = true;
            depth--;
            enter();
            cap_held = false;
            break;
    }
}

/* ---------- Up next's menu ---------- */
static bool rating_ok(void)
{
    struct mp3entry *id3 = playing_id3();
    return id3 && id3->tagcache_idx && rb->global_settings->runtimedb && tagcache_is_usable();
}

static void qm_show(bool open)
{
    qm_from = qm_p;
    qm_t0 = NOW_US();
    qm_open = open;
}

/* the menu of row k: the track playing is rated, the others removed;
   any moved, the one playing too, which plays on; the whole list
   reshuffled, playback paused after a track or an album. A book's
   chapters are its own order, not the playlist's: none removed, moved
   or reshuffled, their info a chapter's. */
static void qm_open_for(int k)
{
    qm_k = k;
    menu_reset(&qmcol, qm_items);
    if (q_book)
    {
        if (rating_ok() && k == book_live_at(&bcol, playing_id3()))
            menu_add(&qmcol, MA_RATING, "Rating");
    }
    else if (k == rb->playlist_get_display_index() - 1)
    {
        if (rating_ok())
            menu_add(&qmcol, MA_RATING, "Rating");
    }
    else
        menu_add(&qmcol, MA_REMOVE, "Remove");
    if (!q_book && qcol.count > 1)
        menu_add(&qmcol, MA_MOVE, "Move");
    /* into a playlist there is: they are listed in the last level's
       memory, which only a menu of the browser's fourth list has */
    if (!q_book && k < qcol.count && qcol.items[k].file && !is_episode(qcol.items[k].file)
        && depth < MAX_LEVELS - 1 && pl_count())
        menu_add(&qmcol, MA_QADDPL, "Add to Playlist");
    if (k < qcol.count && qcol.items[k].file)
        menu_add(&qmcol, MA_INFO, q_book ? "Chapter Info" : "Track Info");
    /* an episode, played or not, as from its show */
    qm_ep = !q_book && k < qcol.count ? ep_lookup(qcol.items[k].file, &qm_ep_done) : -1;
    if (qm_ep >= 0)
        menu_add(&qmcol, MA_PLAYED, qm_ep_done ? "Mark Unplayed" : "Mark Played");
    if (qmcol.count)
        menu_add(&qmcol, MA_SEP, "");
    if (!q_book)
        menu_add(&qmcol, MA_RESHUFFLE, "Reshuffle");
    menu_add(&qmcol, MA_SAVEPL, "Save as Playlist");
    menu_add(&qmcol, MA_PAUSE, "Pause After");
    tick();
    qm_show(true);
}

/* the queue read again, the menu gone at once: its rows changed under it */
static void qm_after(int sel)
{
    qm_reset();
    if (!queue_load(sel))
        queue_show(false);
}

static const char *qm_file(int i)
{
    (void)i;
    return qcol.items[qm_k].file;
}

static void qm_act(void)
{
    int idx = (q_first + qm_k) % MAX(q_amount, 1);
    switch (qmcol.items[qmcol.sel].sort)
    {
        case MA_QADDPL:
        {
            /* the menu turns into the playlists */
            struct column pc;
            rb->memset(&pc, 0, sizeof(pc));
            pc.ar = &arenas[MAX_LEVELS - 1];
            if (!pl_rows(&pc))
                break;
            menu_reset(&qmcol, pc.items);
            qmcol.count = pc.count;
            for (int i = 0; i < pc.count; i++)
                pc.items[i].sort = MA_QADDTO;
            tick();
            break;
        }
        case MA_QADDTO:
        {
            char path[MAX_PATH];
            const struct item *pl = &qmcol.items[qmcol.sel];
            int dup;
            pl_path(pl, path, sizeof(path));
            int n = pl_append(path, 1, qm_file, &dup);
            added_toast(n, dup, pl->name);
            qm_show(false);
            pl_sync(path, NULL);
            break;
        }
        case MA_REMOVE:
            /* the queue is what plays: dropping a track from it is asked
               first, as everything that can't be undone is */
            menu_reset(&qmcol, qm_items);
            menu_add(&qmcol, MA_CANCEL, "Cancel");
            menu_add(&qmcol, MA_REMOVE_OK, "Remove");
            tick();
            break;
        case MA_CANCEL:
            qm_show(false);
            tick();
            break;
        case MA_REMOVE_OK:
            playlist_delete(NULL, idx);
            tick();
            qm_after(MIN(qm_k, rb->playlist_amount() - 1));
            break;
        case MA_MOVE:
            qm_show(false);
            select_row(&qcol, qm_k);
            lift_start(&qcol, 0, queue_fill);
            tick();
            break;
        case MA_INFO:
            info_open(&qcol, qm_k);
            break;
        case MA_PLAYED:
            /* the lists under the sheet follow with the panel's walk */
            ep_set(qm_ep, qcol.items[qm_k].file, !qm_ep_done);
            qm_show(false);
            break;
        case MA_SAVEPL:
            /* the menu stays under the keyboard, gone once saved */
            kb_open("Save as Playlist", pl_new_name(NULL), true, q_save_done);
            break;
        case MA_RESHUFFLE:
            playlist_randomise(NULL, *rb->current_tick, true);
            toast_show(TK_DONE, TI_KIND, "Up next reshuffled", NULL);
            tick();
            qm_after(-1);
            break;
        case MA_PAUSE:
            audio_set_pause_after((audio_get_pause_after() + 1) % PAUSE_AFTER_NUM_MODES);
            tick();
            break;
        case MA_RATING:
        {
            struct mp3entry *id3 = playing_id3();
            if (!rate_edit)
                rate_v = id3 ? clampi(id3->rating, 0, 10) : 0;
            else if (id3 && id3->tagcache_idx)
            {
                id3->rating = rate_v;
                rb->tagcache_update_numeric(id3->tagcache_idx - 1, tag_rating, rate_v);
            }
            rate_edit = !rate_edit;
            tick();
            break;
        }
    }
}

/* Up next's lifted row dropped: the playlist moves it there, or nothing
   moves; the list read again either way */
static void q_drop(bool keep)
{
    int to = qcol.sel, from = lift.from;
    lift_drop(keep);
    if (keep && to != from)
        playlist_move(NULL, (q_first + from) % q_amount, (q_first + to) % q_amount);
    tick();
    qm_after(keep ? to : from);
}

/* a switch flips, a value steps to the next, both applied and saved at
   once; a slider takes the wheel until the next press */
static void panel_select(void)
{
    struct column *c = &cols[depth];
    int k = c->sel;
    const struct prow *p = &c->ps->rows[k];
    const struct settings_list *s = c->ps->set[k];
    if (p->kind == P_PANEL)
    {
        if (depth >= MAX_LEVELS - 1)
            return;
        struct column *n = &cols[depth + 1];
        reset_column(n, depth + 1);
#if BATTERY_CAPACITY_INC > 0
        if (p->off == PANEL_BATTERY)
        {
            big_batt = rb->global_settings->battery_capacity != BATTERY_CAPACITY_DEFAULT;
            panel_open(n, battery_rows, ARRAYLEN(battery_rows), &pst[1]);
        }
        else
#endif
            panel_open(n, fx_rows, ARRAYLEN(fx_rows), &pst[1]);
        header_for(depth + 1);
        start_level(depth + 1, "enter");
        return;
    }
    if (p->kind == P_ACTION && p->off == ACT_UPDATE)
    {
        /* one at a time; nothing to scan against without a database,
           which builds itself when there is none */
        struct tagcache_stat *st = rb->tagcache_get_stat();
        if (!st->ready || st->updating)
            return;
        lib_asked = true;
        lib_scans = st->scans;
        tagcache_update();
        tick();
        return;
    }
    if (p->kind == P_ACTION)    /* ACT_REBUILD: asked first */
    {
        if (depth >= MAX_LEVELS - 1)
            return;
        struct column *m = &cols[depth + 1];
        menu_reset(m, menu_items);
        m->ar = &arenas[depth + 1];
        menu_add(m, MA_CANCEL, "Cancel");
        menu_add(m, MA_REBUILD_OK, "Rebuild Library");
        header_for(depth + 1);
        tick();
        start_level(depth + 1, "menu");
        return;
    }
    if (p->kind == P_LINK && p->lang == LANG_TIME_MENU)
    {
        clk_enter();
        return;
    }
    if (p->kind == P_INFO && p->off == INFO_STORAGE)
    {
        stor_enter();
        return;
    }
    if (p->kind == P_LINK && p->lang == LANG_EQUALIZER)
    {
        eq_enter();
        return;
    }
    if (p->kind == P_LINK && p->lang == LANG_LANGUAGE)
    {
        langs_open();
        return;
    }
    if (p->kind == P_LINK && p->lang == LANG_LEGAL_NOTICES)
    {
        legal_open();
        return;
    }
    if (!s)
        return;
    if (row_slides(p, s))
    {
        editing = !editing;
        tw_go(&tw_edit, editing ? 256 : 0, NOW_US(), T_EDIT);
        if (!editing)
            rb->settings_save();
        session_end();
        session_mark(editing ? "edit open" : "edit close");
        return;
    }
    if (set_is(s, F_BOOL_SETTING))
    {
        bool *b = s->setting;
        *b = !*b;
        if (s->bool_setting->option_callback)
            s->bool_setting->option_callback(*b);
    }
    else
        rb->option_select_next_val(s, false, true);
    rb->settings_save();
    pal_apply();
    load_fonts();
    if (s->setting == &rb->global_settings->shell_appearance
        || s->setting == &rb->global_settings->shell_theme
#if BATTERY_CAPACITY_INC > 0
        || s->setting == &big_batt
#endif
        )
    {
        /* rows come and go below it: the row stays where it is */
        struct column keep = *c;
        panel_open(c, c->ps->src, c->ps->nsrc, c->ps);
        c->sel = keep.sel;
        c->pos = keep.pos;
        c->open_row = keep.open_row;
        c->open_tw = keep.open_tw;
        c->close_row = keep.close_row;
        c->close_tw = keep.close_tw;
    }
    session_mark("setting");
}

static void home_refresh(void);

static void np_toggle(bool open)
{
    if (np_open == open)
        return;
    /* the level underneath shows the cover, as a cover of its own or in
       the selected row's thumbnail: closing is the opening flight played
       backwards, with no sheet. Otherwise the sheet slides down and
       wipes the cover on its way. */
    art_fly = art_fly_ok();
    bool fly = !open && !home_on && (art_at(depth) || art_fly);
    art_rides = !open && !fly;
    /* the capture blends the transition under way: it comes before go() */
    scene_capture();
    if (fly)
    {
        /* no sheet on the way back: the cover flies alone */
        int s = scene_find(sc_a, n_a, NID(ND_SHEET, 0));
        if (s >= 0)
        {
            rb->memmove(&sc_a[s], &sc_a[s + 1], (n_a - s - 1) * sizeof(sc_a[0]));
            n_a--;
        }
        go(TK_UNPLAY, "np fly back");
    }
    np_open = open;
    np_quick = false;
    seek_cancel();
    q_open = false;
    qm_reset();
    vol_shown = false;
    if (!fly)
        go(open ? TK_NP_OPEN : TK_NP_CLOSE, open ? "np open" : "np close");
    if (!open && home_on)
        home_refresh();     /* playback may have stopped meanwhile */
    if (!open)
        book_live();        /* a chapter may have been skipped to */
}

static void qs_toggle(bool open)
{
    if (qs_open == open)
        return;
    scene_capture();
    qs_open = open;
    if (open)
    {
        qs_sel = qs_page = 0;
        seek_cancel();      /* the wheel is the cells' now */
    }
    go(open ? TK_QS_OPEN : TK_QS_CLOSE, open ? "qs open" : "qs close");
}

/* from Light and Sleep to Audio Effects, and back with MENU to the cell
   that opened it: the band grows or shrinks to its page */
static void qs_page_go(int page)
{
    scene_capture();
    qs_page = page;
    qs_sel = page ? 0 : qs_cells() - 1;
    go(TK_QS_OPEN, page ? "qs effects" : "qs back");
}

/* the quick screen's Equalizer: the view Sound's opens, over whatever was
   under the quick screen; it comes back to the quick screen as it closes */
static void qs_eq(void)
{
    if (view == V_EQ)
    {
        qs_toggle(false);       /* the view is under it already */
        return;
    }
    scene_capture();
    eq.from_qs = true;
    eq.np = np_open;
    eq.q = q_open;      /* Up next draws over any view: off while it shows */
    eq.home = home_on;
    eq.view = view;
    qs_open = np_open = q_open = home_on = false;
    eq_open();
    /* Up next and the quick screen cannot fade: the view pushes the
       whole screen out to the left, edge to edge, as Track Info does */
    view_push = true;
}

/* an effect being set: heard at once */
static bool effects_shown(void)
{
    if (view == V_EQ || (qs_open && qs_page))
        return true;
    const struct column *c = &cols[depth];
    return !np_open && !home_on && !view && c->kind == K_PANEL && c->ps == &pst[1]
           && pst[1].src == fx_rows;
}

/* ---------- home ---------- */
/* the track a resume would start, for its cover: loading the saved
   playlist does not start playback */
static uint32_t resume_crc = ~0u;
static void resume_find(void)
{
    struct system_status *gs = rb->global_status;
    if (gs->resume_index < 0)
    {
        resume_ok = false;
        return;
    }
    if (resume_ok && gs->resume_crc32 == resume_crc)
        return;
    unsigned long t0 = NOW_US();
    resume_ok = false;
    struct playlist_track_info info;
    bool have = (rb->playlist_amount() > 0 || rb->playlist_resume() != -1)
                && rb->playlist_get_track_info(NULL, gs->resume_index, &info) >= 0;
    unsigned long t1 = NOW_US();
    if (t1 - t0 > resume_us[0])
        resume_us[0] = t1 - t0;
    if (have)
    {
        rb->strlcpy(resume_path, info.filename, sizeof(resume_path));
        resume_key = resume_show = 0;
        rb->memset(&resume_id3, 0, sizeof(resume_id3));
        int fd = rb->open(resume_path, O_RDONLY);
        if (fd >= 0)
        {
            if (rb->get_metadata(&resume_id3, fd, resume_path))
                track_cover(&resume_id3, &resume_key, &resume_show);
            rb->close(fd);
        }
        resume_crc = gs->resume_crc32;
        resume_ok = true;
    }
    if (NOW_US() - t1 > resume_us[1])
        resume_us[1] = NOW_US() - t1;
    home_us[2] = NOW_US() - t0;
}

/* Now Playing opens over whatever shows it: while something plays, and
   also when a playlist can be resumed, the resume starting once the
   screen is open */
static void np_resume_open(void)
{
    if (!playing_id3())
    {
        /* resume_find reads the card and would freeze the press: the
           start after the transition runs it and reports a failure */
        if (!resume_ok && rb->global_status->resume_index < 0)
            return;
        resume_pending = true;
    }
    np_toggle(true);
}

/* the menu's rows: Now Playing while something plays, Resume when a
   playlist can be resumed, neither otherwise. The selection stays on its
   entry. */
static void home_refresh(void)
{
    int cur = hcol.count ? home_ent[hcol.sel] : H_NP;
    bool playing = playing_id3() != NULL;
    if (!playing)
        resume_find();
    int n = 0, s = 0;
    for (int e = 0; e < H_COUNT; e++)
    {
        if (e == H_NP && !playing && !resume_ok)
            continue;
        if (e == cur)
            s = n;
        home_ent[n] = e;
        home_items[n].name = e == H_NP && !playing ? "Resume" : home_names[e];
        n++;
    }
    hcol.kind = K_HOME;
    hcol.items = home_items;
    hcol.count = n;
    if (s != hcol.sel || !hcol.count)
    {
        hcol.sel = hcol.open_row = s;
        hcol.pos = s * 256;
        tw_set(&hcol.open_tw, 256);
        hcol.close_row = -1;
    }
}

/* Podcasts' or Audiobooks' list in c, or what stands in for it: the
   database at work (the list opens once it is done), or none there */
static void section_list(struct column *c, int e)
{
    c->kind = e == H_PODCASTS ? K_SHOWS : K_BOOKS;
    soon_db = false;
    if (load_column(c))
        return;
    reset_column(c, 0);
    c->kind = K_SOON;
    if (db_pending())
    {
        soon_db = true;
        soon_ctx = e == H_PODCASTS ? "All shows" : "All books";
        soon_count = "";
    }
    else if (e == H_PODCASTS)
    {
        soon_ctx = "No podcasts";
        soon_count = "Episodes go in /Podcasts";
    }
    else
    {
        /* files there that the database has not taken in */
        bool files = false;
        DIR *dir = rb->opendir("/Audiobooks");
        if (dir)
        {
            struct dirent *de;
            while (!files && (de = rb->readdir(dir)))
                files = de->d_name[0] != '.';
            rb->closedir(dir);
        }
        soon_ctx = files ? "Not in the library yet" : "No audiobooks";
        soon_count = !files ? "Books go in /Audiobooks"
                   : rb->global_settings->tagcache_autoupdate ? "Added at the next restart"
                   : "Turn on Auto Update in Settings";
    }
}

/* SELECT on home: Now Playing opens over it (a resume starts once it has
   opened); a section takes the screen, its title growing
   out of the entry */
static void home_select(void)
{
    int e = home_ent[hcol.sel];
    if (e == H_NP)
    {
        np_resume_open();
        return;
    }
    /* the panel already says all there is: nothing to open */
    if ((e == H_PODCASTS && !pod.any && pod_known)
        || (e == H_BOOKS && !bk.count && bk_known))
        return;
    struct column *c = &cols[0];
    reset_column(c, 0);
    soon_db = false;
    psel.on = false;
    if (addt.on)
    {
        /* left without its menu, by USB: level 1 has its memory back */
        addt.on = false;
        arenas[1].size += PLTRACKS_MEM;
    }
    if (e == H_MUSIC)
    {
        c->kind = K_ROOT;
        c->items = root_items;
        c->count = ARRAYLEN(root_items);
    }
    else if (e == H_SETTINGS)
    {
        c->kind = K_SETS;
        c->items = pcat_items;
        c->count = NPCATS;
    }
    else if (e == H_PODCASTS || e == H_BOOKS)
        section_list(c, e);
    else if (e == H_PLAYLISTS)
    {
        c->kind = K_PLAYLISTS;
        if (load_column(c) && c->count > 1)
            col_place(c, 1);    /* the first playlist, New Playlist above it */
        else if (!c->count)
        {
            static char where[MAX_PATH + 16];
            rb->snprintf(where, sizeof(where), "Playlists go in %s", pl_dir());
            reset_column(c, 0);
            c->kind = K_SOON;
            soon_ctx = "No playlists";
            soon_count = where;
        }
    }
    scene_capture();
    section = e;
    home_on = false;
    depth = 0;
    header_for(0);
    go(TK_HOME_OPEN, "home open");
}

static void home_back(void)
{
    scene_capture();
    home_on = true;
    home_refresh();
    go(TK_HOME_BACK, "home back");
}

static void np_volume(int dir)
{
    int v = rb->global_status->volume + dir;
    v = clampi(v, rb->sound_min(SOUND_VOLUME),
               MIN(rb->sound_max(SOUND_VOLUME), rb->global_settings->volume_limit));
    rb->global_status->volume = v;
    rb->sound_set(SOUND_VOLUME, v);
    if (!vol_shown || vol_vis() == 0)
        session_mark("volume");
    vol_shown = true;
    vol_env.t0 = NOW_US();
}

static void light_by(int dir)
{
#ifdef HAVE_BACKLIGHT_BRIGHTNESS
    if (light_cur < 0)
        light_cur = rb->global_settings->brightness;
    if (!light_easing())
        light_sync = true;      /* starting: sync the clock to the loop's */
    int v = clampi(rb->global_settings->brightness + 2 * dir,
                   MIN_BRIGHTNESS_SETTING, MAX_BRIGHTNESS_SETTING);
    rb->global_settings->brightness = v;    /* light_step walks to it */
#else
    (void)dir;
#endif
}

static void seek_start(void)
{
    struct mp3entry *id3 = playing_id3();
    if (!id3 || !id3->length)
        return;
    seek_on = true;
    seek_ms = id3->elapsed;
    seek_t0 = NOW_US();
    session_mark("seek");
}

static void seek_by(long ms)
{
    struct mp3entry *id3 = playing_id3();
    if (!id3)
    {
        seek_on = false;
        return;
    }
    seek_ms = MAX(0, MIN(seek_ms + ms, (long)id3->length - 1));
    seek_t0 = NOW_US();
}

/* Seeking follows the wheel's angle itself, read every frame (the wheel's
   events come four clicks at a time, and drop while a frame draws). A
   click, 1/96 of a turn, is worth a 400th of the track or chapter turned
   slowly (a quarter a turn, a quarter second at least), up to 8 times that
   turned two turns a second: the speed, smoothed over about 100 ms, sets
   the gain, which grows with its square so a slow turn stays precise. */
#ifdef HAVE_WHEEL_POSITION
#define SEEK_V_FULL 192     /* clicks a second at full gain: 2 turns */
static int seek_wpos = -1;
static unsigned long seek_wus;  /* when seek_wpos was read */
static int seek_v;              /* clicks a second, smoothed */
static void seek_wheel(void)
{
    unsigned long now = NOW_US();
    int w = seek_on ? rb->wheel_status() : -1;
    if (w < 0 || seek_wpos < 0)
        seek_v = 0;             /* touched again: from slow */
    else
    {
        int d = w - seek_wpos;
        if (d < -48) d += 96;
        else if (d > 48) d -= 96;
        long dt = (long)MAX(now - seek_wus, 1000ul);
        int v = (int)MIN((long)(d < 0 ? -d : d) * 1000000L / dt, 2000L);
        int k = (int)MIN(dt * 256 / (100000L + dt), 256L);
        seek_v += (v - seek_v) * k / 256;
        if (d)
        {
            struct mp3entry *id3 = playing_id3();
            const struct item *fc = file_chapter(id3, seek_ms);
            long span = fc ? fc->len : id3 ? (long)id3->length : 0;
            long step = MAX(250L, span / 400);
            long f = MIN((long)seek_v, (long)SEEK_V_FULL) * 256 / SEEK_V_FULL;
            long gain = 256 + 7 * (f * f / 256);            /* 1 to 8, in 256ths */
            seek_by(d * (step * gain / 256));
        }
    }
    seek_wpos = w;
    seek_wus = now;
}
#endif

/* PREV / NEXT held: the playhead winds every frame, by the time the frame
   took, at a speed that grows the longer it is held: a 40th of the track
   or chapter a second at first (8 s at least), four times that after 3 s,
   so a two-hour book takes about 12 s end to end and a song 8 */
#define T_WIND_RAMP 3000000ul   /* us to full speed */
static void seek_wind(void)
{
    if (!seek_on || !seek_hold)
        return;
    unsigned long now = NOW_US();
    struct mp3entry *id3 = playing_id3();
    const struct item *fc = file_chapter(id3, seek_ms);
    long span = fc ? fc->len : id3 ? (long)id3->length : 0;
    int ramp = (int)(MIN(now - seek_wind_t0, T_WIND_RAMP) / (T_WIND_RAMP / 256));
    long rate = MAX(8000L, span / 40);              /* ms a second */
    rate += 3 * (rate / 256) * ramp;
    long dt = (long)MIN((now - seek_wind_at) / 1000, 100ul);    /* ms, a stall's capped */
    long ms = rate * dt / 1000;
    if (ms)
    {
        seek_by(seek_hold * ms);
        seek_wind_at = now;
    }
}

static void seek_apply(void)
{
    if (seek_on && playing_id3())
    {
        rb->audio_pre_ff_rewind();
        rb->audio_ff_rewind(seek_ms);
    }
    seek_on = false;
    seek_hold = 0;
}

/* previous / next in a file of chapters: the chapter's start, or the one
   before it in its first seconds; the file's edges are the track's.
   False when the track skips. */
static bool chapter_skip(int dir)
{
    struct mp3entry *cur = playing_id3();
    long el = cur ? (long)cur->elapsed : 0;
    int k = chapter_at(&bcol, cur, el);
    if (k < 0 || bcol.items[k].seek < 0)
        return false;
    if (dir > 0)
    {
        if (++k >= bcol.count)
            return false;
    }
    else if (el - bcol.items[k].seek < SKIP_THRESH)
    {
        if (k == 0)
            return false;
        k--;
    }
    rb->audio_pre_ff_rewind();
    rb->audio_ff_rewind(bcol.items[k].seek);
    return true;
}

/* SELECT, tapped, in Now Playing */
static void np_select(void)
{
    if (q_open)
        queue_play();
    else if (np_quick)
    {
        if (np_chip < np_nchips())      /* the track may have changed */
            np_chip_btns[np_chip].act(np_chip_btns[np_chip].arg);
        else
            np_chip = np_nchips() - 1;
    }
    else if (seek_on)
        seek_apply();
    else
        seek_start();
}

/* ---------- per-frame update ---------- */
static bool col_moving(const struct column *c)
{
    return c->pos != c->sel * 256 || tw_moving(&c->open_tw, now_us) || c->close_row >= 0;
}

/* a column chases its target (exponential approach); its rows open and
   close on their tweens, the closed one let go once shut */
static bool col_step(struct column *c, int k)
{
    bool anim = col_moving(c);
    int target = c->sel * 256;
    if (c->pos != target)
    {
        int diff = target - c->pos;
        int s = diff * k / 256;
        if (s == 0) s = diff > 0 ? 1 : -1;
        if (diff > -4 && diff < 4) s = diff;
        c->pos += s;
    }
    if (c->close_row >= 0 && !tw_moving(&c->close_tw, now_us))
        c->close_row = -1;
    return anim;
}

static bool update(unsigned long now)
{
    static unsigned long last;
    int dt = last ? (int)((now - last) / 1000) : 16;
    last = now;
    bool anim = false;
    hero_prefetch();

    if (tk_on)
    {
        if ((int)((now - tk_t0) / 1000) >= tk_total[tkind])
        {
            tk_on = false;
            art_fly = false;    /* the row draws its own thumbnail again */
        }
        anim = true;
    }
    if (edit_p != tw_edit.to)
    {
        edit_p = tw_at(&tw_edit, now);
        anim = true;
    }
    if (vol_shown)
    {
        if (vol_vis() == 0) vol_shown = false;
        anim = true;
    }
    if (seek_on && !seek_hold && now - seek_t0 > T_SEEK_IDLE * 1000ul)
        seek_apply();

    int k = clampi(dt * 256 / (SCROLL_TAU + dt), 1, 256);
    for (int i = 0; i <= depth; i++)
        anim |= col_step(&cols[i], k);
    if (home_on)
        anim |= col_step(&hcol, k);
    if (q_open)
        anim |= col_step(&qcol, k);
    if (qm_p != (qm_open ? 256 : 0))
    {
        int t = clampi((int)((now - qm_t0) / 1000) * 256 / T_LEVEL, 0, 256);
        qm_p = lerp(qm_from, qm_open ? 256 : 0, t);
        anim = true;
    }
    if (qm_p)
        anim |= col_step(&qmcol, k);
    return anim;
}

/* ---------- input ---------- */

/* what the system says, whatever is on screen: the views keep the
   buttons, never these */
static void handle_event(long b)
{
    /* the USB screen runs in there, the disk away from the cache, and
       returns once unplugged */
    if (b == SYS_USB_CONNECTED)
    {
        art_exit();
        charge_toast_at = 0;    /* a host: the USB screen says it */
        launch_cancel();        /* its list will not be there after */
    }
    if (b == SYS_CHARGER_CONNECTED)
        charge_toast_at = *rb->current_tick + HZ;
    /* turned off while it charges: it stays up, on the charging screen;
       the core's power-off timer stopped */
    if (b == SYS_POWEROFF && rb->charger_inserted())
    {
        cancel_shutdown();
        charge_go = quit = true;
        return;
    }
#ifdef HAVE_HEADPHONE_DETECTION
    /* the core pauses what plays when they go */
    if (b == SYS_PHONE_UNPLUGGED && rb->audio_status() == AUDIO_STATUS_PLAY)
        toast_show(TK_INFO, TI_PHONES, "Headphones unplugged", "Playback paused");
#endif
    /* the frame log, while the disk is still ours: read once plugged in */
    if (b == SYS_USB_CONNECTED)
        write_log();
    if (rb->default_event_handler(b) == SYS_USB_CONNECTED)
        usb_back = quit = true;
}

static void handle(long b)
{
    if (b & SYS_EVENT)
    {
        handle_event(b);
        return;
    }
    long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
    bool rep = b & BUTTON_REPEAT, rel = b & BUTTON_REL;
    bool np = np_open;

    if (kb.swallow && base == kb.swallow)
    {
        /* the rest of the hold that closed the keyboard, whatever else
           comes between; a new press is not */
        if (rel || rep)
        {
            if (rel)
                kb.swallow = 0;
            return;
        }
        kb.swallow = 0;
    }
    if (view == V_KB && kb_handle(b))
        return;
    if (lift.c && lift.c != &qcol && pl_move_handle(b))
        return;
    if (view == V_CLOCK && !np && !qs_open && clk_handle(b))
        return;
    if (view == V_STORAGE && !np && !qs_open && stor_handle(b))
        return;
    if (view == V_EQ && !np && !qs_open && eq_handle(b))
        return;
    /* over Up next, the info keeps the keys but the quick screen's */
    if (view == V_INFO && !qs_open
        && (info_handle(b)
            || (np && (b & ~(BUTTON_REPEAT | BUTTON_REL)) != BUTTON_MENU)))
        return;
    if (view == V_LEGAL && !np && !qs_open && legal_handle(b))
        return;
    if (base == BUTTON_SCROLL_FWD || base == BUTTON_SCROLL_BACK)
    {
        if (rel)
            return;
        int dir = base == BUTTON_SCROLL_FWD ? 1 : -1;
        int fast = wheel_notches();
        if (qs_open)
        {
            const struct qs_btn *qb = qs_btn_at(MIN(qs_sel, qs_cells() - 1));
            if (qb->step)
                qb->step(qb->arg, dir * fast);
        }
        else if (np && q_open && lift.c == &qcol)
            lift_step(dir);
        else if (np && q_open && rate_edit)
        {
            int v = clampi(rate_v + dir, 0, 10);
            if (v != rate_v)
                tick();
            rate_v = v;
        }
        else if (np && q_open && qm_open)
            move_sel(&qmcol, dir);
        else if (np && q_open)
            move_sel(&qcol, dir);
        else if (np && np_quick)
        {
            /* the wheel sets the value, as on the quick screens */
            const struct qs_btn *qb = &np_chip_btns[MIN(np_chip, np_nchips() - 1)];
            if (qb->step)
                qb->step(qb->arg, dir * fast);
        }
        else if (np && seek_on)
        {
#ifdef HAVE_WHEEL_POSITION
            if (rb->wheel_status() >= 0)
                return;     /* seek_wheel follows the turn itself */
#endif
            /* a hundredth of the track, or of the chapter of a file, a
               notch; turned fast, up to a tenth an event */
            struct mp3entry *id3 = playing_id3();
            const struct item *fc = file_chapter(id3, seek_ms);
            long span = fc ? fc->len : id3 ? (long)id3->length : 0;
            long step = MAX(1000L, span / 100);
            seek_by(dir * MIN(step * fast, MAX(step, span / 10)));
        }
        else if (np)
            np_volume(dir);
        else if (home_on)
            move_sel(&hcol, dir);
        else if (editing)
        {
            setting_step(cols[depth].ps->set[cols[depth].sel], dir, fast);
            pal_apply();    /* auto's hours */
        }
        else
            move_sel(&cols[depth], dir);
        return;
    }

    switch (base)
    {
        case BUTTON_MENU:
            /* held, anywhere: the quick screen */
            if (rep && !menu_long)
            {
                menu_long = true;
                qs_toggle(!qs_open);
                break;
            }
            if (!rel)
                break;
            if (menu_long)
                menu_long = false;
            else if (qs_open && qs_page) qs_page_go(0);
            else if (qs_open) qs_toggle(false);
            else if (np)
            {
                if (q_open && lift.c == &qcol) q_drop(false);
                else if (q_open && rate_edit) rate_edit = false;
                else if (q_open && qm_open) qm_show(false);
                else if (q_open) queue_show(false);
                else if (np_quick) np_quick = false;
                else if (seek_on) seek_on = false;      /* cancel: playback never moved */
                else np_toggle(false);
            }
            else if (editing) panel_select();
            else if (home_on) np_resume_open();
            else if (psel.on && cols[depth].kind == K_PLTRACKS)
            {
                /* Select ends, the list stays */
                psel_end();
                tick();
            }
            else if (addt.on && cols[depth].review) at_review_back();
            else if (depth > 0) start_level(depth - 1, "back");
            else if (addt.on) addt_leave();
            else home_back();
            break;
        case BUTTON_SELECT:
            if (qs_open)
            {
                /* the wheel sets a value, PREV/NEXT move the focus: the
                   click acts. Audio Effects opens its page, the Equalizer
                   its view, Sleep and a setting step to their next value;
                   Light only follows the wheel */
                if (!rel)
                    break;
                qs_sel = MIN(qs_sel, qs_cells() - 1);   /* playback may have stopped */
                const struct qs_btn *qb = qs_btn_at(qs_sel);
                if (qb->act)
                    qb->act(qb->arg);
                break;
            }
            if (np && q_open && (qm_open || lift.c == &qcol))
            {
                /* the menu's row acts, the lifted row drops, at once */
                if (rel)
                    sel_long = false;
                else if (!rep && !sel_long)
                {
                    if (lift.c == &qcol) q_drop(true);
                    else qm_act();
                    sel_long = true;    /* the release belongs to this press */
                }
                break;
            }
            if (np)
            {
                /* tap: lookup (or the chip / queue row); hold: the chips,
                   on an Up next row its menu */
                if (rep && !sel_long)
                {
                    sel_long = true;
                    if (q_open)
                        qm_open_for(qcol.sel);
                    else
                    {
                        seek_cancel();
                        np_quick = !np_quick;
                        np_chip = 0;
                    }
                }
                else if (rel)
                {
                    if (!sel_long)
                        np_select();
                    sel_long = false;
                }
                break;
            }
            /* a row with a menu acts on release: held, its menu opens. A
               book goes on where it was left. */
            if (!home_on && menu_on(cols[depth].kind))
            {
                bool book = cols[depth].kind == K_BOOKS;
                if (!rel && !rep)
                    ep_press = true;
                else if (rep && ep_press && !sel_long)
                {
                    sel_long = true;
                    menu_open();
                }
                else if (rel)
                {
                    if (ep_press && !sel_long)
                    {
                        if (book) book_resume();
                        else enter();
                    }
                    ep_press = sel_long = false;
                }
                break;
            }
            if (rel)
                sel_long = ep_press = false;    /* a mark may have left the episodes */
            if (rel || rep)
                break;
            if (home_on)
                home_select();
            else if (cols[depth].kind == K_PANEL)
                panel_select();
            else if (cols[depth].kind == K_MENU)
                menu_act();
            else
                enter();
            if (np_open)
                sel_long = true;    /* the release belongs to this press */
            break;
        case BUTTON_PLAY:
            /* nothing loaded (after a restart, at a playlist's end): a
               press starts where playback stopped, as Home's Resume does,
               once the next frame is out. Held, PLAY only shows Now
               Playing, as everywhere else: the resume waits there, paused,
               for a press. */
            if (rep && !play_long)
            {
                play_long = true;
                if (!playing_id3() && !resume_pending)
                    resume_scan = true;
                if (!np) np_toggle(true);
                else if (playing_id3()) queue_show(!q_open);
            }
            else if (rel)
            {
                if (!play_long && (rb->audio_status() & AUDIO_STATUS_PLAY))
                {
                    if (rb->audio_status() & AUDIO_STATUS_PAUSE) rb->audio_resume();
                    else rb->audio_pause();
                }
                else if (!play_long && !resume_pending)
                    resume_pending = resume_ok
                                     || rb->global_status->resume_index >= 0;
                play_long = false;
            }
            break;
        case BUTTON_LEFT:
        case BUTTON_RIGHT:
        {
            if (qs_open)
            {
                if (rel)    /* round the cells, the last one next to the first */
                    qs_sel = (qs_sel + (base == BUTTON_RIGHT ? 1 : qs_cells() - 1))
                             % qs_cells();
                break;
            }
            if (np && !q_open && np_quick)
            {
                if (rel)
                    np_chip = (np_chip + (base == BUTTON_RIGHT ? 1 : np_nchips() - 1))
                              % np_nchips();
                break;
            }
            /* tap: previous / next track; hold: wind, jumping on release */
            int dir = base == BUTTON_RIGHT ? 1 : -1;
            if (!np || q_open || !playing_id3())
                break;
            if (rep)
            {
                if (!seek_hold)
                {
                    seek_start();
                    if (!seek_on)
                        break;
                    seek_hold = dir;
                    seek_wind_t0 = seek_wind_at = NOW_US();
                }
                /* seek_wind moves it, every frame */
            }
            else if (rel)
            {
                if (seek_hold)
                    seek_apply();
                else
                {
                    seek_on = false;
                    if (!chapter_skip(dir))
                    {
                        if (dir > 0) rb->audio_next();
                        else rb->audio_prev();
                    }
                }
            }
            break;
        }
        default:
            handle_event(b);
            break;
    }
}

/* ---------- setup ---------- */

/* ---------- home's numbers, read at start; the podcast panel again as
   episodes play and get marked ---------- */
static int count_unique(int tag)
{
    struct tagcache_search tcs;
    int n = 0;
    if (!rb->tagcache_search(&tcs, tag))
        return 0;
    while (rb->tagcache_get_next(&tcs, tcs_buf, sizeof(tcs_buf)))
        if (tcs_buf[0] && tcs_buf[0] != '<')    /* not "<Untagged>" */
            n++;
    rb->tagcache_search_finish(&tcs);
    return n;
}

/* the panels' walks, a slice per pass (sw_step): over every filename
   the first time, an entry a disk read, 0.5-1.5 s on device — never
   taken in one pass, the files of other kinds read past included; then
   over the episodes or the books the walk found (fw_cache), off the
   disk altogether. The pod walk keeps the podcast heard last; the
   book walk the book heard last, then a second pass sums its files'
   time left. Nothing heard yet: the newest stands in. */
#define SW_BUDGET 8000ul            /* one pass's slice, in us */
enum { SW_IDLE, SW_POD, SW_BOOK, SW_BOOK_LEFT };
static struct {
    int phase;
    bool searching;
    bool disk;                      /* this phase reads the disk */
    unsigned run;                   /* the owe this walk serves */
    struct tagcache_search tcs;
    struct fwalk w;                 /* the episodes or the books only */
    struct fwlist l;                /* its finds, walking every file */
    struct podpanel p;              /* scratch: committed when done */
    struct bookpanel b;
    uint32_t keys[BOOKS_MAX];
    long best, best_mt;
} sw;

static void sw_stop(void)
{
    if (sw.searching)
        rb->tagcache_search_finish(&sw.tcs);
    sw.searching = false;
    scans_owed |= sw.run;           /* still owed, walked again later */
    sw.run = 0;
    sw.phase = SW_IDLE;
}

/* a walk of the kind reads the disk: over every filename, its finds not
   held, or with the database not in RAM */
static bool sw_cold(int kind)
{
    struct fwcache *fc = &fw_cache[kind];
    return !rb->tagcache_is_in_ram() || !fc->ok
           || rb->tagcache_get_stat()->total_entries != fc->total;
}

/* a phase opened; false when the database will not take a search */
static bool sw_begin(int phase)
{
    sw.phase = phase;
    sw.disk = sw_cold(phase == SW_POD ? FW_EP : FW_BOOK);
    sw.best = phase == SW_POD ? -1 : 0;
    sw.best_mt = -1;
    if (phase == SW_POD)
        rb->memset(&sw.p, 0, sizeof(sw.p));
    else if (phase == SW_BOOK)
        rb->memset(&sw.b, 0, sizeof(sw.b));
    sw.searching = fw_begin(&sw.w, phase == SW_POD ? FW_EP : FW_BOOK, &sw.tcs, &sw.l);
    if (!sw.searching)
        sw_stop();
    return sw.searching;
}

static void sw_pod_one(const char *path)
{
    if (!is_episode(path))
        return;
    struct epinfo e;
    ep_read(&sw.tcs, path, playing_id3(), &e);
    sw.p.unread += e.state == EP_NEW;
    sw.p.any = true;
    if (e.last < sw.best || (e.last == sw.best && e.mtime <= sw.best_mt))
        return;
    sw.best = e.last;
    sw.best_mt = e.mtime;
    sw.p.in_prog = e.state == EP_PROG;
    sw.p.left_min = (int)((MAX(0, e.len - e.at) + 59999) / 60000);
    rb->strlcpy(sw.p.path, path, sizeof(sw.p.path));
    if (!entry_tag(&sw.tcs, tag_title, sw.p.ep, sizeof(sw.p.ep)))
        rb->strlcpy(sw.p.ep, rb->strrchr(sw.p.path, '/') + 1, sizeof(sw.p.ep));
    sw.p.key = ep_show(&sw.tcs, sw.p.path, sw.p.show, sizeof(sw.p.show));
}

static void sw_book_one(const char *path)
{
    if (!is_book_file(path))
        return;
    struct epinfo e;
    ep_read(&sw.tcs, path, playing_id3(), &e);
    uint32_t key = entry_book(&sw.tcs, path, fn_buf, sizeof(fn_buf));
    int k = 0;
    while (k < sw.b.count && sw.keys[k] != key)
        k++;
    if (k == sw.b.count && k < BOOKS_MAX)
        sw.keys[sw.b.count++] = key;
    if (e.state == EP_NEW || e.last <= sw.best)
    {
        if (sw.b.heard || e.mtime <= sw.best_mt)
            return;
        sw.best_mt = e.mtime;       /* the stand-in */
    }
    else
    {
        sw.best = e.last;
        sw.b.heard = true;
    }
    sw.b.key = key;
    rb->strlcpy(sw.b.title, fn_buf, sizeof(sw.b.title));
    rb->strlcpy(sw.b.path, path, sizeof(sw.b.path));
}

static void sw_left_one(const char *path)
{
    if (!is_book_file(path))
        return;
    if (entry_book(&sw.tcs, path, fn_buf, sizeof(fn_buf)) != sw.b.key)
        return;
    struct epinfo e;
    ep_read(&sw.tcs, path, playing_id3(), &e);
    long left = e.state == EP_DONE ? 0 : e.state == EP_PROG ? MAX(0, e.len - e.at) : e.len;
    if (!rb->strcmp(path, sw.b.path))
        sw.b.left_file = left;
    else
        sw.b.left_other += left;
}

static bool home_db_ready;      /* the scan found the database up */

static void home_scan(void)
{
    unsigned long t0 = NOW_US();
    struct tagcache_stat *st = rb->tagcache_get_stat();
    home_db_ready = st && st->ready;
    if (st && st->ready)
    {
        lib_tracks = st->total_entries;
        lib_albums = count_unique(tag_album);
        lib_artists = count_unique(tag_virt_canonicalartist);
        /* the panels' walks, away from the keypress */
        scans_owed |= OWE_POD | OWE_BOOK;
    }
    home_us[0] = NOW_US() - t0;
    home_us[1] = 0;

    n_playlists = pl_count();
}

/* home opened before the database was up (boot, USB just gone): its
   numbers and panels catch up once it is */
static bool home_watch(void)
{
    static long due;
    if (home_db_ready || !home_on || !TIME_AFTER(*rb->current_tick, due))
        return false;
    due = *rb->current_tick + HZ / 2;
    struct tagcache_stat *st = rb->tagcache_get_stat();
    if (!st || !st->ready)
        return false;
    /* counting on the disk database contends with the boot work, and
       the playlists' count reads their folder */
    if (ram_coming() || !disk_up())
        return false;
    home_scan();
    return true;
}

/* a scan added or removed files (renamed over USB, say): every list
   kept of the database is redone, the panels walk again and the grid
   draws a new bag. Deletions leave the entry count alone, so the walks'
   memory cannot tell by itself. */
static bool db_gen_watch(void)
{
    static long due;
    if (!TIME_AFTER(*rb->current_tick, due))
        return false;
    due = *rb->current_tick + HZ / 2;
    struct tagcache_stat *st = rb->tagcache_get_stat();
    /* the empty panels follow the scan */
    bool was = db_updating;
    int checked = db_checked;
    db_updating = st && st->updating;
    db_checked = db_updating ? st->processed_entries : 0;
    /* General's Update Library row counts along */
    bool moved = (home_on || cols[depth].kind == K_PANEL)
                 && (db_updating != was || db_checked != checked);
    if (lib_asked && st && st->scans != lib_scans && !st->updating)
    {
        char d[40] = "Nothing new";
        if (st->scan_new && st->scan_changed)
            rb->snprintf(d, sizeof(d), "%d added, %d changed", st->scan_new,
                         st->scan_changed);
        else if (st->scan_new || st->scan_changed)
            rb->snprintf(d, sizeof(d), "%d %s", st->scan_new + st->scan_changed,
                         st->scan_new ? "added" : "changed");
        toast_show(TK_DONE, TI_KIND, "Library updated", d);
        lib_asked = false;
        moved = true;
    }
    /* the core bumps the generation once its RAM copy is back, or
       could not come back: the lists read from disk then */
    if (!st || !st->ready || st->generation == db_gen_seen || !disk_up())
        return moved;
    db_gen_seen = st->generation;
    db_regens++;
    for (int k = 0; k < FW_KINDS; k++)
        fw_cache[k].ok = false;
    hg_bag_want = true;
    home_scan();
    return true;
}

/* a pod walk committed: the panel and the lists under it */
static void sw_pod_done(void)
{
    pod = sw.p;
    pod_known = true;
    pp_mark();
    if (!home_on && section == H_PODCASTS
        && (cols[depth].kind == K_SHOWS || cols[depth].kind == K_EPISODES))
        pod_reload();
}

/* a book walk committed */
static void sw_book_done(void)
{
    bk = sw.b;
    bk_known = true;
    pp_mark();
    struct mp3entry *cur = playing_id3();
    bool is = cur && is_book_file(cur->path);
    if (is)
    {
        char title[8];
        bcol_load(book_of(cur->path, id3_book_tag(cur), title, sizeof(title)));
    }
    if (q_open && q_book)
    {
        if (is && bcol.count > 1)
        {
            qcol.items = bcol.items;
            qcol.count = bcol.count;
            col_place(&qcol, clampi(qcol.sel, 0, bcol.count - 1));
        }
        else
            queue_show(false);
    }
    if (!home_on && section == H_BOOKS
        && (cols[depth].kind == K_BOOKS || cols[depth].kind == K_CHAPTERS))
        book_reload();
}

/* a panel's walk owed or under way: it waits for a quiet disk */
static bool sw_busy(void)
{
    return scans_owed || sw.phase != SW_IDLE;
}

/* a slice of the walks owed; true when a panel changed */
static bool sw_step(void)
{
    /* a growing buffer is a refill under way: wait it out, the state
       keeps (the drive flag alone looks quiet between its bursts). The
       figure is read without the buffer's lock, held across disk work:
       this very line waited on it 0.6 and 1.5 s on device. */
    static size_t buf_prev;
    size_t used = buf_used_peek();
    bool filling = used > buf_prev;
    buf_prev = used;
    if (filling)
        return false;
    if (sw.phase == SW_IDLE)
    {
        if (!scans_owed)
            return false;
        /* a panel's walk at a time, each begun on its own terms: one
           that reads the disk waits for the database's RAM copy and
           for the drive to be up, one that does not begins at once */
        unsigned run = scans_owed & OWE_POD ? OWE_POD : OWE_BOOK;
        if (sw_cold(run == OWE_POD ? FW_EP : FW_BOOK) && (ram_coming() || !disk_up()))
            return false;
        sw.run = run;
        scans_owed &= ~run;
        unsigned long tb = NOW_US();
        bool ok = sw_begin(run == OWE_POD ? SW_POD : SW_BOOK);
        sw_begin_max = MAX(sw_begin_max, NOW_US() - tb);
        if (!ok)
        {
            scans_owed |= sw.run;   /* the database busy: owed still */
            sw.run = 0;
            return false;
        }
    }
    else if (sw.disk && !disk_up())
        return false;       /* the drive went down under a held walk */
    unsigned long t0 = NOW_US();
    do
    {
        unsigned long te = NOW_US();
        bool later = false;
        if (fw_next_in(&sw.w, t0, SW_BUDGET, &later))
        {
            if (sw.phase == SW_POD)
                sw_pod_one(tcs_buf);
            else if (sw.phase == SW_BOOK)
                sw_book_one(tcs_buf);
            else
                sw_left_one(tcs_buf);
            sw_entry_max = MAX(sw_entry_max, NOW_US() - te);
            continue;
        }
        sw_skip_max = MAX(sw_skip_max, NOW_US() - te);
        if (later)
            return false;   /* the slice went into other kinds' files */
        /* the walk ran out: this phase is done */
        fw_end(&sw.w);
        sw.searching = false;
        if (sw.phase == SW_POD)
            sw_pod_done();
        else if (sw.phase == SW_BOOK && sw.b.path[0]
                 && sw_begin(SW_BOOK_LEFT))
            continue;
        else
            sw_book_done();
        sw.phase = SW_IDLE;
        sw.run = 0;
        if (home_on)
            home_refresh();
        sw_done_max = MAX(sw_done_max, NOW_US() - te);
        return true;
    } while (NOW_US() - t0 < SW_BUDGET);
    return false;
}

/* ---------- in and out ---------- */
/* with the covers' decode scratch, the full-size cache's and an artist's
   covers ahead */
#define SHELL_MEM   ((2u << 20) - (80u << 10) + ART_SCRATCH \
                     + ALBUM_AHEAD * ART_PX * sizeof(fb_data))
static char shell_mem[SHELL_MEM + PLTRACKS_MEM] __attribute__((aligned(16)));

/* once: the memory shared out, the fonts loaded */
static void setup(void)
{
    rb = plugin_get_api();
    char *buf = shell_mem;
    size_t size = SHELL_MEM;
    art_carve(&buf, &size);
    /* level 1 holds the long lists (all artists / albums), level 0 the
       podcasts' shows, level 4 only a menu, which keeps nothing there, or
       Add to Playlist's playlists in its place; the queue gets an eighth */
    size_t share[MAX_LEVELS] = { size / 16, size * 9 / 32 + PLTRACKS_MEM, size / 4,
                                 size / 4, size / 32 };
    for (int i = 0; i < MAX_LEVELS; i++)
    {
        arenas[i].base = buf;
        arenas[i].size = share[i] & ~(size_t)15;
        buf += arenas[i].size;
    }
    qarena.base = buf;
    qarena.size = (size / 8 - 64) & ~(size_t)15;

    load_fonts();
    ring_init();
    pcat_names();
    panels_restore();
    /* the entry's fixed address, taken while nothing contends for it */
    if (!(rb->audio_status() & AUDIO_STATUS_PLAY))
        live_id3 = rb->audio_current_track();
    chip_set[0] = rb->find_setting(&rb->global_settings->playlist_shuffle);
    chip_set[1] = rb->find_setting(&rb->global_settings->repeat_mode);
    /* Normalize Volume keeps from clipping, settings saved before it too */
    if (rb->global_settings->replaygain_settings.type != REPLAYGAIN_OFF
        && !rb->global_settings->replaygain_settings.noclip)
        sc_set(true);
}

/* home, from an empty scene: its rows walk in the way they come back from
   a section. At the start, and after USB, the library maybe changed. */
static void open_home(void)
{
    depth = 0;
    np_open = q_open = qs_open = editing = false;
    lift.c = NULL;
    qm_reset();
    edit_p = 0;
    tw_set(&tw_edit, 0);
    reset_column(&cols[0], 0);
    reset_column(&hcol, 0);
    home_scan();
    home_on = true;
    home_refresh();
    n_a = 0;
    go(TK_HOME_BACK, "open");
}

/* the whole screen, drawn straight into */
static void screen_take(void)
{
    rb->viewport_set_defaults(&vp_full, SCREEN_MAIN);
    vp_full.x = vp_full.y = 0;
    vp_full.width = LCD_WIDTH;
    vp_full.height = LCD_HEIGHT;
    vp_full.font = FONT_UI;
    vp_clip = vp_full;
    rb->lcd_set_viewport(&vp_full);
    fb = vp_full.buffer->fb_ptr;
    fb_stride = vp_full.buffer->stride;
}

/* the screen taken from the theme, and the covers coming again */
static void show(void)
{
    pal_apply();
    rb->viewportmanager_theme_enable(SCREEN_MAIN, false, NULL);
    screen_take();
    art_start();
}

/* the boot screen is up: the core's waits until the interface draw under
   its logo */
static bool boot_up;

void shell_boot(void)
{
    rb = plugin_get_api();
    boot_up = true;
    pal_apply();
    screen_take();
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    paint_mask(BOOT_LOGO_X, BOOT_LOGO_Y, BOOT_LOGO_W, BOOT_LOGO_H, boot_logo,
               C_ACCENT, 256);
    rb->lcd_update();
    /* the interface's fonts, while there is room for them: a commit left
       for this boot borrows all of the free memory until it ends, and
       they are what its status is written in. setup() finds them loaded */
    load_fonts();
}

static void hide(void)
{
    toast_on = false;
    art_exit();
    rb->lcd_set_viewport(NULL);
    rb->viewportmanager_theme_undo(SCREEN_MAIN, true);
}

/* the battery: a warning at 10 %, again at 5 %; charging, or a level
   back over 15 %, starts over */
static int batt_warned = 100;
static bool batt_watch(void)
{
    int lvl = rb->battery_level();
    if (lvl < 0)
        return false;
    if (rb->charger_inserted() || lvl > 15)
    {
        batt_warned = 100;
        return false;
    }
    int step = lvl <= 5 ? 5 : lvl <= 10 ? 10 : 100;
    if (step >= batt_warned)
        return false;
    batt_warned = step;
    char d[48];
    rb->snprintf(d, sizeof(d), step == 5 ? "%d%% left · Connect to charge" : "%d%% left", lvl);
    toast_show(TK_WARN, TI_BATTERY, "Battery low", d);
    return true;
}

#if BATTERY_CAPACITY_INC > 0
/* Battery's header, its charge and time left, written again when they
   change: a capacity stepped moves the time left within a few seconds */
static bool batt_hdr_watch(void)
{
    static char seen[40];
    char now[40];
    const struct column *c = &cols[depth];
    if (home_on || c->kind != K_PANEL || c->ps->src != battery_rows)
    {
        seen[0] = '\0';
        return false;
    }
    info_value(INFO_BATTERY, now, sizeof(now));
    if (!rb->strcmp(now, seen))
        return false;
    bool first = !seen[0];
    rb->strlcpy(seen, now, sizeof(seen));
    if (first)
        return false;       /* header_for wrote it on the way in */
    header_for(depth);
    return true;
}
#endif

/* the database at work, ten times a second while a header shows it
   (Music's, the shows', the books'): its bar, and the header again once
   it starts or ends. A list it kept from opening opens once it is done. */
static unsigned long db_seen_us;
static bool db_watch(unsigned long now)
{
    if (home_on || now - db_seen_us < 100000)
        return false;
    db_seen_us = now;
    bool changed = false;
    if (db_cols_wait && !db_blocked())
    {
        /* the columns that waited out the indexer fill in */
        db_cols_wait = false;
        for (int i = 0; i <= depth; i++)
            if (cols[i].stale)
            {
                load_column(&cols[i]);
                col_place(&cols[i], 0);
                header_for(i);
                changed = true;
            }
    }
    if (soon_db && depth == 0 && cols[0].kind == K_SOON && !db_pending())
    {
        reset_column(&cols[0], 0);
        section_list(&cols[0], section);
        header_for(0);
        changed = true;
    }
    int w = db_wait();
    for (int i = 0; i <= depth; i++)
    {
        int k = cols[i].kind;
        if (k != K_ROOT && k != K_SHOWS && k != K_BOOKS && !(k == K_SOON && soon_db))
            continue;
        if (hdrs[i].busy != (w != -1))
            header_for(i);
        else if (!hdrs[i].busy || (w == hdrs[i].wait && w != BAR_UNKNOWN))
            continue;
        hdrs[i].wait = w;
        changed = true;
    }
    return changed;
}

/* power in with no host to take the iPod over: a toast once it settles */
static bool charge_watch(void)
{
    if (!charge_toast_at || TIME_BEFORE(*rb->current_tick, charge_toast_at))
        return false;
    charge_toast_at = 0;
    int lvl = rb->battery_level();
    if (!rb->charger_inserted() || lvl < 0)
        return false;
    char d[8];
    rb->snprintf(d, sizeof(d), "%d%%", lvl);
    toast_show(TK_INFO, TI_CHARGING, "Charging", d);
    return true;
}

static bool upd_dirty;      /* the restart prompt was answered Later */

static void run(void)
{
    bool dirty = true;
    unsigned long np_drawn = 0;     /* Now Playing's last frame */
    unsigned long art_seen = 0;
    long last_min = -1;
    long live_due = *rb->current_tick + 10 * HZ;   /* the podcast rows' minutes */
    unsigned long t_end = NOW_US();     /* end of the previous loop's work */
    bool ui_up = false;
#ifdef HAS_BUTTON_HOLD
    bool hold_was = rb->button_hold();
#endif
    live = true;
    while (!quit)
    {
        bool anim = tk_on || vol_shown || edit_p != (editing ? 256 : 0) || clk_moving()
                    || light_easing()
                    || stor_busy() || eq_moving() || seek_on || mk.at
                    || (q_open && col_moving(&qcol)) || qm_p != (qm_open ? 256 : 0)
                    || (qm_p && col_moving(&qmcol)) || art_fading()
                    || toast_moving(NOW_US());
        for (int i = 0; i <= depth; i++)
            anim |= col_moving(&cols[i]);
        if (home_on)
            anim |= col_moving(&hcol);
        anim |= hg_step(home_on && !tk_on && hcol.count
                        && home_ent[hcol.sel] == H_MUSIC
                        && rb->is_backlight_on(true), &dirty);
        boost(&ui_up, anim);
        if (!anim)
            session_end();      /* idle: the next movement is a new animation */
        /* while the art loader works, look for what it brings in often */
        long tmo = art_idle ? HZ / 2 : HZ / 25;
        if (np_open && !tk_on)
            tmo = MIN(tmo, HZ / 4);     /* the elapsed time redraws at 4 Hz */
        if (view == V_KB && kb.touched)
            tmo = 1;            /* the thumb on the wheel: follow it closely */
        if (plf.on)
            tmo = 1;            /* a playlist's tracks being named */
        if (hg_vis)
            tmo = MIN(tmo, HZ / 25);    /* the drift: subpixel edges at 25 Hz */
        if (sw.phase || scans_owed)
            tmo = MIN(tmo, HZ / 25);    /* the panels' walk under way */
        if (toast_on && !anim)  /* up again when it starts fading out */
            tmo = clampi(env_due(&toast.env, NOW_US()) * HZ / 1000 + 1, 1, tmo);
        long scr_ms = scr_next(NOW_US());
        if (scr_ms >= 0 && !anim)   /* the scrolling text's next step */
            tmo = clampi(scr_ms * HZ / 1000 + 1, 1, tmo);
        /* the fonts found no room (a database commit at boot borrows all
           free memory): tried again every few seconds */
        static long fonts_retry;
        if (fonts_missing && TIME_AFTER(*rb->current_tick, fonts_retry))
        {
            fonts_retry = *rb->current_tick + 5 * HZ;
            load_fonts();
            if (!fonts_missing)
                dirty = true;
        }
        long b = anim ? rb->button_get(false) : rb->button_get_w_tmo(tmo);
        unsigned long t_in = NOW_US();
        if (b != BUTTON_NONE)
        {
            ui_input_us = t_in;
            if (!IS_SYSEVENT(b))
                disk_for_user();
        }
#ifdef HAS_BUTTON_HOLD
        /* the switch let go comes before the first press */
        bool hold = rb->button_hold();
        if (hold_was && !hold)
            disk_for_user();
        hold_was = hold;
#endif
        wd_ww_name = NULL;
        wd_ww_us = 0;
        wd_disk0 = storage_disk_is_active();
        wd_wakes0 = disk_wakes[0] + disk_wakes[1];
        long wd_b = 0;
        while (b != BUTTON_NONE)
        {
            wd_b = b;
            /* a button other than the wheel, which is the volume there,
               finds the launch done: the queue it skips in or leaves,
               the core's track on Now Playing */
            if (!IS_SYSEVENT(b) && !(b & (BUTTON_SCROLL_FWD | BUTTON_SCROLL_BACK)))
            {
                launch_run();
                if (launch.ran)
                    launch_cancel();
            }
            handle(b);
            dirty = true;
            b = rb->button_get(false);
        }
        unsigned long t_hd = NOW_US();
        if (quit)
            break;
        if (stor.depth >= 0)
        {
            stor_step(8000);
            dirty |= stor.depth < 0;    /* the walk ended */
        }
        dirty |= plf_step(8000);
        dirty |= upd_dirty;
        upd_dirty = false;
        makeup_step(false);
        low_latency(effects_shown());
#ifdef HAVE_WHEEL_POSITION
        seek_wheel();
        dirty |= kb_wheel();
#endif
        seek_wind();
        dirty |= light_step(NOW_US());
        bool kb_held = kb_step();
        if (!anim && !tk_on)
        {
            unsigned long ww = NOW_US();
            dirty |= home_watch();
            dirty |= db_gen_watch();
            wd_watch("home", &ww);
            if (pod_watch())
                dirty = true;
            wd_watch("podcasts", &ww);
            if (book_watch())
                dirty = true;
            wd_watch("books", &ww);
            if (TIME_AFTER(*rb->current_tick, live_due))
            {
                live_due = *rb->current_tick + 10 * HZ;
                dirty |= pod_live();
                dirty |= book_live();
                wd_watch("live rows", &ww);
            }
            dirty |= batt_watch();
#if BATTERY_CAPACITY_INC > 0
            dirty |= batt_hdr_watch();
#endif
            dirty |= db_watch(NOW_US());
            wd_watch("db", &ww);
            dirty |= charge_watch();
            dirty |= sw_step();
            wd_watch("scans", &ww);
        }
        if (snd_req && TIME_AFTER(*rb->current_tick, snd_req + 30 * HZ))
        {
            snd_req = 0;        /* a build no play followed */
            art_poke();         /* the hero's decode waited on the start */
        }
        if (!launch.seen && launch.ran)     /* the covers' thread ran it */
        {
            launch.seen = true;
            dirty = true;
        }
        dirty |= launch_fail();
        if (recent_stale && !launch_waiting())
        {
            recent_stale = false;
            recent_sync();
            dirty = true;
        }
        dirty |= pend_watch();
        if (snd_req && !launch_waiting()    /* what it replaces still plays */
            && rb->mixer_channel_status(PCM_MIXER_CHAN_PLAYBACK) == CHANNEL_PLAYING)
        {
            snd_last_ms = (*rb->current_tick - snd_req) * (1000 / HZ);
            if (snd_last_ms > snd_max_ms)
                snd_max_ms = snd_last_ms;
            snd_now.ms = MIN(snd_last_ms, 65535ul);
            snd_now.pass_ms = MIN(launch_last_ms, 65535ul);
            snd_log[snd_n % SND_KEPT] = snd_now;
            snd_n++;
            snd_req = 0;
            art_poke();         /* the hero's decode waited on the start */
        }
        dirty |= wait_shown;    /* a wait left over the frame goes */
        wait_shown = false;

        unsigned long t_up = NOW_US();
        now_us = t_up;
        /* the screen moving holds the decodes back, a cover fading in does not */
        bool moving = update(t_up);
        if (moving || tk_on)
            ui_move_us = t_up;
        anim = moving || hg_moving()
               || art_fading() || toast_moving(t_up) || clk_moving() || eq_moving()
               || seek_on       /* the playhead follows the wheel or a held key */
               || kb_held       /* a held button fills its mark */
               || light_easing() /* brightness glides between frames too */
               || (view == V_STORAGE && stor.known
                   && t_up - stor.known_t0 < T_STOR_FADE * 1000ul);
        if (art_arrival != art_seen)
        {
            art_seen = art_arrival;
            /* a fade of its own, not the tail of what the user started */
            if (!cur_sess && !rb->strcmp(pending_what, "idle"))
                session_mark("cover in");
            anim = true;
        }
        /* up before this frame: a cover that just came in starts a fade
           the top of the loop did not know about */
        if (anim)
            boost(&ui_up, true);
        unsigned long t_clk = NOW_US();
        struct tm *tm = rb->get_time();
        if (tm && tm->tm_min != last_min)
        {
            last_min = tm->tm_min;
            pal_apply();    /* auto turning */
            dirty = true;
        }
        if (np_open && !tk_on && t_up - np_drawn >= 250000)
            dirty = true;       /* elapsed time moves */
        if (addt.stale)
        {
            addt.stale = false;
            dirty = true;       /* Add Tracks: a row's count still to read */
        }
        /* the scrolling text steps on its own, but not under a toast */
        scr_ms = scr_next(t_up);
        if (scr_ms == 0 && toast_on)
            dirty = true;

        unsigned long t0 = NOW_US();
        seg_cur.outside = t_in - t_end;
        seg_cur.input = t_up - t_in;
        seg_cur.update = t_clk - t_up;
        seg_cur.clock = t0 - t_clk;
        unsigned long t2 = 0;
        if (anim || dirty)
        {
#ifdef HAVE_THREAD_CPU_TIME
            cpu_frame_start();
#endif
            draw_frame();
            toast_frame(NOW_US());
#ifdef HAVE_THREAD_CPU_TIME
            lcd_cpu_begin();
#endif
            unsigned long t1 = NOW_US();
            rb->lcd_update();
            t2 = NOW_US();
#ifdef HAVE_THREAD_CPU_TIME
            lcd_cpu_end(t2 - t1);
#endif
            if (anim)
                session_frame(t0, t1 - t0);
            else
                session_end();
#ifdef HAVE_THREAD_CPU_TIME
            lcd_prev = lcd_cur;
#endif
            seg_prev.draw = t1 - t0;
            seg_prev.lcd = t2 - t1;
            art_prev = us_art;
            dec_prev = art_decoding;
            dirty = false;
            if (np_open && !tk_on)
                np_drawn = t0;
            /* no blind sleep here: Now Playing's pace lives in the button
               wait's timeout, so a wheel notch or a key wakes the loop at
               once — the old sleep gated every input on NP at 4 Hz, and
               notches gathered into one late, bunched event */
            rb->yield();        /* threads are cooperative: let playback run */
        }
        else
        {
            session_end();
            seg_prev.draw = seg_prev.lcd = 0;
            if (scr_ms == 0)
                scr_step(t0);
        }
        /* a launch the covers' thread could not take runs once the
           transition is over: it is synchronous and would freeze it */
        if (!tk_on && launch.phase == LP_ASKED)
        {
            launch_run();
            dirty = true;
        }
        if (!tk_on && resume_pending)
        {
            struct system_status *gs = rb->global_status;
            resume_pending = false;
            resume_find();          /* the disk, kept out of the press */
            if (!resume_ok)
                play_failed(true);
            else
            {
                if (!snd_req
                    && rb->mixer_channel_status(PCM_MIXER_CHAN_PLAYBACK) != CHANNEL_PLAYING)
                    snd_arm('r');
                rb->playlist_resume_track(gs->resume_index, gs->resume_crc32,
                                          gs->resume_elapsed, gs->resume_offset);
            }
            if (home_on && !np_open)
                home_refresh();     /* Resume is Now Playing now */
        }
        /* a long PLAY with nothing loaded: Now Playing opened empty; the
           resume's track and cover are read once the slide is over */
        if (!tk_on && resume_scan)
        {
            resume_scan = false;
            if (!playing_id3() && !resume_pending)
                resume_find();
        }
        t_end = NOW_US();
        seg_prev.after = t2 ? t_end - t2 : 0;
        if (t_end - t_in > WD_US)
            wd_note(t_end - t_in, t_hd - t_in, wd_b, view, np_open, tk_on);
    }
    session_end();
    boost(&ui_up, false);
    low_latency(false);
    makeup_step(true);
    live = false;
}

/* ---------- the USB screen, drawn for the core's (usb_screen.c) ---------- */
/* Two states, each three parts that rise into place while fading in, one
   after the other: connected (title, subtitle, the dock connector), and
   the host done with the disk (a tick drawn into its ring, title,
   subtitle). One state goes to the other by playing its way in
   backwards. */
#define USB_RISE    40      /* px each part rises as it fades in */
#define T_USB_RISE  420     /* ms, each part */
#define T_USB_STATE (200 + T_USB_RISE)  /* ms, a state's way in */
#define USB_ART_X   78
#define T_TICK_RING 420     /* ms, the ring draws itself, from the part's start */
#define T_TICK_IN   300     /* ms, then the stroke, from the part's start */
#define T_TICK_DRAW 260
enum { USB_IN, USB_STOPPED, USB_NONE };
enum { UP_TITLE, UP_SUB, UP_DOCK, UP_TICK };
static const struct usbpart { char what; short y, delay; const char *s; }
usb_parts[2][3] = {
    {   /* the title at the mock-up's baseline */
        { UP_TITLE, 40, 0, "USB connected" },
        { UP_SUB, 73, 70, "Eject before disconnecting" },
        { UP_DOCK, 110, 200, NULL },
    },
    {
        { UP_TICK, 0, 0, NULL },
        { UP_TITLE, 140, 130, "Disconnected" },
        { UP_SUB, 173, 200, "You can unplug safely" },
    },
};
static bool ready, usb_up;
static int usb_min, usb_lvl, usb_font = -1, usb_state = USB_NONE;

static void usb_bar(void)
{
    struct tm *tm = rb->get_time();
    usb_min = tm ? tm->tm_min : -1;
    usb_lvl = rb->battery_level();
    draw_statusbar(LCD_WIDTH);
}

/* the dock connector is a coverage mask (white: none, black: full),
   painted in the accent: it follows the theme with nothing made for it.
   vis 0..256 fades it in. */
static void usb_art(int y, int vis)
{
    /* mixed per channel at 8 bits, not blend_at's 5: its rounding turns
       the light tints grey */
    const fb_data *m = (const fb_data *)usb_dock;
    for (int j = 0; j < BMPHEIGHT_usb_dock; j++, m += BMPWIDTH_usb_dock)
    {
        if (y + j >= LCD_HEIGHT)
            break;
        fb_data *d = fb + (y + j) * fb_stride + USB_ART_X;
        for (int i = 0; i < BMPWIDTH_usb_dock; i++)
        {
            int g = 63 - ((m[i] >> 5) & 63);    /* green: the finest channel */
            if (g)
                d[i] = mix(d[i], C_LINE, (g * 256 / 63) * vis >> 8);
        }
    }
}

/* The tick, the mock-up's: a ring 3 px wide, and a stroke 4 px wide over
   it, out of it at the top right. Its pixels are computed once, in 1/64
   px, each with its coverage and how far along its line it lies (the
   ring's angle clockwise from 12 o'clock, the stroke's length), for it to
   draw itself. */
#define TICK_CX Q6(159.5)
#define TICK_CY Q6(88.5)
struct tickpx { short x, y, u; unsigned char cov, ring; };
static struct tickpx tickpx[1600];
static int ntick, tick_len;

static void tick_init(void)
{
    static const int px[3] = { Q6(150.10), Q6(160.83), Q6(193.11) };
    static const int py[3] = { Q6(85.69), Q6(99.51), Q6(66.42) };
    int len[2];
    for (int k = 0; k < 2; k++)
    {
        int dx = px[k + 1] - px[k], dy = py[k + 1] - py[k];
        len[k] = isqrt(dx * dx + dy * dy);
    }
    tick_len = len[0] + len[1];
    for (int y = 54; y < 124; y++)
        for (int x = 125; x < 198; x++)
        {
            int cx = x * 64 + 32, cy = y * 64 + 32;
            int dx = cx - TICK_CX, dy = cy - TICK_CY;
            int d = isqrt(dx * dx + dy * dy);
            int c = MIN(cov64(Q6(31.5) - d), cov64(d - Q6(28.5)));
            if (c && ntick < (int)ARRAYLEN(tickpx))
                tickpx[ntick++] = (struct tickpx){ x, y, angle_cw(dx, dy),
                                                 c * 255 / 64, 1 };
            /* the stroke's two segments, square ends, the corner round */
            int best = 0, bu = 0;
            for (int k = 0; k < 2; k++)
            {
                int vx = px[k + 1] - px[k], vy = py[k + 1] - py[k];
                int wx = cx - px[k], wy = cy - py[k];
                int s = (wx * vx + wy * vy) / len[k];       /* along */
                int n = (wx * vy - wy * vx) / len[k];       /* across */
                int cc = cov64(Q6(2) - (n < 0 ? -n : n))
                         * MIN(cov64(s), cov64(len[k] - s)) / 64;
                if (cc > best)
                {
                    best = cc;
                    bu = (k ? len[0] : 0) + clampi(s, 0, len[k]);
                }
            }
            int jx = cx - px[1], jy = cy - py[1];
            int cj = cov64(Q6(2) - isqrt(jx * jx + jy * jy));
            if (cj > best)
            {
                best = cj;
                bu = len[0];
            }
            if (best && ntick < (int)ARRAYLEN(tickpx))
                tickpx[ntick++] = (struct tickpx){ x, y, bu, best * 255 / 64, 0 };
        }
}

/* the tick dy px low, vis 0..256 faded in, its ring and stroke drawn
   0..256 of their way */
static void usb_tick(int dy, int vis, int ring, int stroke)
{
    int rl = ring * (1024 + 8) / 256, sl = stroke * (tick_len + 64) / 256;
    for (int i = 0; i < ntick; i++)
    {
        const struct tickpx *p = &tickpx[i];
        int y = p->y + dy;
        if (y >= LCD_HEIGHT)
            continue;
        /* the drawn end softened over 1 px; the mock-up's opacities, the
           ring 50 %, the stroke 75 % */
        int f = p->ring ? clampi((rl - p->u) * 32, 0, 256)
                        : clampi((sl - p->u) * 4, 0, 256);
        if (!f)
            continue;
        int a = ((p->cov * (p->ring ? 128 : 192) >> 8) * f >> 8) * vis >> 8;
        fb_data *d = fb + y * fb_stride + p->x;
        *d = mix(*d, C_LINE, a);
    }
}

/* a state t ms into its way in */
static void usb_frame(int state, long t)
{
    fill(0, SB_H, LCD_WIDTH, LCD_HEIGHT - SB_H, C_BG);
    for (int i = 0; i < 3; i++)
    {
        const struct usbpart *pt = &usb_parts[state][i];
        long e = t - pt->delay;
        if (e <= 0)
            continue;
        int p = ease(MIN(256, (int)(e * 256 / T_USB_RISE)));
        int dy = USB_RISE * (256 - p) / 256;
        switch (pt->what)
        {
            case UP_TITLE:
            {
                /* the title's size is this screen's only */
                int tf = usb_font >= 0 ? usb_font : fonts[F_TITLE], w;
                rb->font_getstringsize((const unsigned char *)pt->s, &w, NULL, tf);
                rb->lcd_setfont(tf);
                rb->lcd_set_foreground(mix(C_BG, C_FG, p));
                rb->lcd_putsxy((LCD_WIDTH - w) / 2, pt->y + dy,
                               (const unsigned char *)pt->s);
                break;
            }
            case UP_SUB:
                text((LCD_WIDTH - text_w(pt->s, F_SUB)) / 2, pt->y + dy, pt->s,
                     F_SUB, mix(C_BG, C_MUTED, p));
                break;
            case UP_DOCK:
                usb_art(pt->y + dy, p);
                break;
            case UP_TICK:
                usb_tick(dy, p, ease(MIN(256, (int)(e * 256 / T_TICK_RING))),
                         e <= T_TICK_IN ? 0 :
                         ease(MIN(256, (int)((e - T_TICK_IN) * 256 / T_TICK_DRAW))));
                break;
        }
    }
}

/* from the state shown to another: the first's way in backwards, then
   the other's */
static void usb_play(int to)
{
    long back = usb_state == USB_NONE ? 0 : T_USB_STATE, t;
    boost(&usb_up, true);
    unsigned long t0 = NOW_US();
    do
    {
        t = (NOW_US() - t0) / 1000;
        if (t < back)
            usb_frame(usb_state, back - t);
        else
            usb_frame(to, MIN(t - back, T_USB_STATE));
        rb->lcd_update_rect(0, SB_H, LCD_WIDTH, LCD_HEIGHT - SB_H);
        rb->yield();
    } while (t < back + T_USB_STATE);
    boost(&usb_up, false);
    usb_state = to;
}

bool shell_usb_begin(void)
{
    if (!ready)
        return false;
    rb->viewportmanager_theme_enable(SCREEN_MAIN, false, NULL);
    rb->lcd_set_viewport(&vp_full);
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    usb_bar();
    usb_font = rb->font_load(big_font_files[font_theme]);
    if (!ntick)
        tick_init();
    /* every glyph drawn once, cached while the font files are still
       there: once the disk is the host's, only the cache is left */
    usb_frame(USB_IN, T_USB_STATE);
    usb_frame(USB_STOPPED, T_USB_STATE);
    text_w("0123456789:%", F_CAP);
    fill(0, SB_H, LCD_WIDTH, LCD_HEIGHT - SB_H, C_BG);
    rb->lcd_update();
    rb->backlight_on();
    return true;
}

void shell_usb_show(void)
{
    usb_play(USB_IN);
}

void shell_usb_stopped(bool stopped)
{
    int to = stopped ? USB_STOPPED : USB_IN;
    if (to == usb_state)
        return;
    rb->backlight_on();
    usb_play(to);
}

void shell_usb_end(void)
{
    if (usb_font >= 0)
        rb->font_unload(usb_font);
    usb_font = -1;
    usb_state = USB_NONE;
}

void shell_usb_tick(void)
{
    struct tm *tm = rb->get_time();
    if ((tm ? tm->tm_min : -1) == usb_min && rb->battery_level() == usb_lvl)
        return;
    usb_bar();
    rb->lcd_update_rect(0, 0, LCD_WIDTH, SB_H);
}

/* the big title the USB and battery screens share, centred */
static void big_title(int f, const char *s, int y, unsigned c)
{
    int tf = f >= 0 ? f : fonts[F_TITLE], w;
    rb->font_getstringsize((const unsigned char *)s, &w, NULL, tf);
    rb->lcd_setfont(tf);
    rb->lcd_set_foreground(c);
    rb->lcd_putsxy((LCD_WIDTH - w) / 2, y, (const unsigned char *)s);
}

/* ---------- restart after an update ---------- */
/* A new firmware copied over USB: restart now or later, on the selector of
   Time & Date, Restart chosen. The wheel or LEFT/RIGHT choose, SELECT
   answers, MENU is Later. Restarting, the screen says so and fills a bar
   as ROLO loads, flushes and jumps. */
#define UPD_SEG_Y   150
#define UPD_BAR_X   100
#define UPD_BAR_Y   170
#define UPD_BAR_W   120

/* the title, the subtitle under it whatever the theme's title font; the
   pair ends at bottom */
static void upd_screen(const char *title, const char *sub, int bottom)
{
    use_full();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    usb_bar();
    int sy = bottom - font_h[F_SUB];
    big_title(-1, title, sy - font_h[F_TITLE], C_FG);
    text((LCD_WIDTH - text_w(sub, F_SUB)) / 2, sy, sub, F_SUB, C_MUTED);
}

static void upd_draw(struct tween *seg, int sel, unsigned long now)
{
    upd_screen("Update installed", "Restart your iPod to use it", UPD_SEG_Y - 18);
    static const char *const lab[2] = { "Restart", "Later" };
    w_seg(HOME_X, UPD_SEG_Y, LCD_WIDTH - 2 * HOME_X, lab, 2, tw_at(seg, now), sel,
          256, 256);
    rb->lcd_update();
}

/* ROLO's steps: 0 loading, 1 loaded, 2 flushed, 3 jumping */
static void UNUSED_ATTR upd_progress(int step)
{
    if (step == 0)
        upd_screen("Restarting", "Back in a few seconds", UPD_BAR_Y - 18);
    w_bar(UPD_BAR_X, UPD_BAR_Y, UPD_BAR_W, 4, met->radius ? 2 : 0, step + 1, 4,
          C_SURFACE, C_ACCENT);
    rb->lcd_update();
}

/* General's Rebuild Library: playback stops, for the commit's memory and
   because nothing it plays from will be left, and the core removes the
   database and builds it anew. The screen is held meanwhile: there is no
   library to show. Its stages: the play counts saved and the old files
   removed, the walk (the first half of the bar, when the files can be
   counted ahead), the commit (the second), the play counts put back.
   Plugged in on the way, the walk gives up and the core starts over
   once out. */
static void lib_rebuild(void)
{
    enum { PREPARING, WALKING, SAVING, FINISHING };
    struct tagcache_stat *st = rb->tagcache_get_stat();
    int n0 = st->rebuilds, stage = PREPARING;
    rb->audio_stop();
    tagcache_rebuild();
    rb->button_clear_queue();
    while ((st = rb->tagcache_get_stat())->rebuilds == n0)
    {
        /* the walk is the core at work with no database left: a scan
           this waits behind still has one */
        if (st->commit_step > 0)
            stage = SAVING;
        else if (stage == SAVING)
            stage = FINISHING;
        else if (stage == PREPARING && !st->ready && st->phase != TC_PH_IDLE
                 && st->phase != TC_PH_READERS)
            stage = WALKING;
        char sub[32];
        int bar = stage == FINISHING ? 256 : 0;
        rb->strlcpy(sub, stage == PREPARING ? "Preparing" : stage == SAVING ? "Saving"
                         : "Finishing", sizeof(sub));
        if (stage == WALKING)
        {
            rb->snprintf(sub, sizeof(sub), "%d files", st->processed_entries);
            bar = st->progress >= 0 ? st->progress * 128 / 100 : BAR_UNKNOWN;
        }
        else if (stage == SAVING)
            bar = 128 + (st->commit_step - 1) * 128
                        / MAX(1, tagcache_get_max_commit_step());
        upd_screen("Rebuilding Library", sub, UPD_BAR_Y - 18);
        w_bar(UPD_BAR_X, UPD_BAR_Y, UPD_BAR_W, 4, met->radius ? 2 : 0,
              bar, 256, C_SURFACE, C_ACCENT);
        rb->lcd_update();
        rb->reset_poweroff_timer();
        long b = rb->button_get_w_tmo(HZ / 10);
        if (b & SYS_EVENT)
            rb->default_event_handler(b);
    }
    if (st->ready)
    {
        char n[24];
        rb->snprintf(n, sizeof(n), "%d tracks", st->total_entries);
        toast_show(TK_DONE, TI_KIND, "Library rebuilt", n);
    }
}

/* -1: the interface is not up, the core asks; 0: later; 1: restart, the
   restarting screen up and ROLO set to fill its bar */
int shell_ask_restart(void)
{
    if (!ready)
        return -1;
    struct tween seg;
    int sel = 0;
    tw_set(&seg, 0);
    rb->backlight_on();
    rb->button_clear_queue();
    for (;;)
    {
        unsigned long now = NOW_US();
        upd_draw(&seg, sel, now);
        long b = rb->button_get_w_tmo(tw_moving(&seg, now) ? 1 : HZ);
        if (b == BUTTON_NONE)
            continue;
        if (b & SYS_EVENT)
        {
            /* plugged in again: asked again once it is out */
            if (rb->default_event_handler(b) == SYS_USB_CONNECTED)
            {
                sel = 1;
                break;
            }
            continue;
        }
        int to = sel;
        switch (b)
        {
            case BUTTON_SCROLL_FWD: case BUTTON_SCROLL_FWD | BUTTON_REPEAT:
            case BUTTON_RIGHT:
                to = 1;
                break;
            case BUTTON_SCROLL_BACK: case BUTTON_SCROLL_BACK | BUTTON_REPEAT:
            case BUTTON_LEFT:
                to = 0;
                break;
        }
        if (to != sel)
        {
            tick();
            sel = to;
            /* now, not the frame's: the wait may have lasted seconds */
            tw_go(&seg, sel * 256, NOW_US(), T_CLK_STEP);
        }
        if (b == (BUTTON_SELECT | BUTTON_REL))
            break;
        if (b == (BUTTON_MENU | BUTTON_REL))
        {
            sel = 1;
            break;
        }
    }
    if (sel == 0)
    {
#ifdef HAVE_ROLO
        rolo_progress = upd_progress;
#endif
        return 1;
    }
    upd_dirty = true;
    return 0;
}

/* ---------- the charging screen: the iPod turned off as it charges ---------- */
/* Turned off with power in, the iPod stays up on this screen instead,
   playback paused, the backlight going off as it does unplugged. Power
   out, it turns off; a button pressed while lit goes home; turned off
   again, it is. The way in is the USB screen's: the battery, the title,
   the subtitle rising into place one after the other, the level filling
   up behind, then its mark: the bolt fading in, or once full, the tick
   drawing itself. Charging becoming charged fills the rest up, the bolt
   and the texts fading out, the new ones rising in. */
#define BATT_X      118     /* the mock-ups' battery, 96x52 */
#define BATT_Y      62
#define LVL_X0      Q6(4.5) /* the level's span in it, 1/64 px */
#define LVL_X1      Q6(78.5)
#define LVL_Y0      8
#define LVL_Y1      44
#define LVL_R       Q6(2)   /* its right corners, part full */
#define T_LVL_IN    250     /* ms, the level starts filling, from the way in */
#define T_FILL      700     /* ms, empty to full */
#define T_BOLT      200
#define T_SWAP_OUT  150     /* ms, the texts and the bolt going */
enum { CH_CHARGING, CH_CHARGED };
struct charge {
    int st, lvl, from;      /* the state; its level, the one it fills from, 0..256 */
    bool again;             /* charging become charged: the battery already up */
    char pct[8], was[8];    /* charging's subtitle, now and as it goes */
};
static const char *const charge_title[] = { "Charging", "Charged" };
static int charge_font = -1;

/* full: the charger done, or the gauge at the top */
static bool charge_full(int pct)
{
    return pct >= 100 || (pct >= 90 && !rb->charging_state());
}

/* the level f 0..256 of the battery at x, y, vis 0..256: the full one cut
   at its right edge, its corners rounded */
static void batt_level(int x, int y, int f, int vis)
{
    if (f <= 0 || vis <= 0)
        return;
    if (f >= 256)
    {
        paint_mask(x, y, ART_BATT_FULL_W, ART_BATT_FULL_H, art_batt_full, C_ACCENT, vis);
        return;
    }
    int r = LVL_X0 + (LVL_X1 - LVL_X0) * f / 256;
    int iw = MIN((r >> 6) + 1, ART_BATT_FULL_W);
    for (int j = LVL_Y0; j < LVL_Y1; j++)
    {
        const unsigned char *m = art_batt_full + j * ART_BATT_FULL_W;
        fb_data *d = fb + (y + j) * fb_stride + x;
        int cy = j * 64 + 32;
        int ey = MAX(Q6(LVL_Y0) + LVL_R - cy, cy - (Q6(LVL_Y1) - LVL_R));
        for (int i = 0; i < iw; i++)
        {
            if (!m[i])
                continue;
            int ex = i * 64 + 32 - (r - LVL_R);
            int c = ex > 0 && ey > 0 ? cov64(LVL_R - isqrt(ex * ex + ey * ey))
                                     : cov64(r - (i * 64 + 32));
            if (c)
                d[i] = mix(d[i], C_ACCENT,
                           ((m[i] + (m[i] >> 7)) * c >> 6) * vis >> 8);
        }
    }
}

/* the tick on the full level, drawn 0..256 of its way */
static void batt_tick(int x, int y, int drawn)
{
    int sl = drawn * (255 + 8) / 256;
    x += ART_BATT_TICK_X;
    y += ART_BATT_TICK_Y;
    for (int j = 0; j < ART_BATT_TICK_H; j++)
    {
        const unsigned char *m = art_batt_tick + j * ART_BATT_TICK_W;
        const unsigned char *u = art_batt_tick_pos + j * ART_BATT_TICK_W;
        fb_data *d = fb + (y + j) * fb_stride + x;
        for (int i = 0; i < ART_BATT_TICK_W; i++)
        {
            /* the drawn end softened over about a pixel */
            int f = m[i] ? clampi((sl - u[i]) * 32, 0, 256) : 0;
            if (f)
                d[i] = mix(d[i], C_ONSEL, (m[i] + (m[i] >> 7)) * f >> 8);
        }
    }
}

/* how long its way in lasts, ms */
static long charge_len(const struct charge *c)
{
    long fill = T_FILL * (c->lvl - c->from) / 256;
    long mark = (c->again ? T_SWAP_OUT : T_LVL_IN) + fill
                + (c->st == CH_CHARGED ? T_TICK_DRAW : T_BOLT);
    return MAX(mark, c->again ? T_SWAP_OUT + 70 + T_USB_RISE : 130 + T_USB_RISE);
}

/* a part rising into place, e ms after it starts: how far, 0..256 */
static int rise(long e)
{
    return e <= 0 ? 0 : ease(MIN(256, (int)(e * 256 / T_USB_RISE)));
}

/* its way in, t ms along */
static void charge_frame(const struct charge *c, long t)
{
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    int pb = c->again ? 256 : rise(t);
    int by = BATT_Y + USB_RISE * (256 - pb) / 256;
    paint_mask(BATT_X, by, ART_BATT_BODY_W, ART_BATT_BODY_H, art_batt_body, C_LINE, pb);
    /* charging become charged: the bolt gone before the rest fills */
    long l0 = c->again ? T_SWAP_OUT : T_LVL_IN, fill_ms = T_FILL * (c->lvl - c->from) / 256;
    int f = c->lvl;
    if (t < l0 + fill_ms)
        f = c->from + (c->lvl - c->from)
                      * ease(clampi((int)((t - l0) * 256 / MAX(fill_ms, 1)), 0, 256)) / 256;
    batt_level(BATT_X, by, f, pb);
    long e = t - l0 - fill_ms;     /* into the mark */
    if (c->st == CH_CHARGED)
    {
        if (e > 0)
            batt_tick(BATT_X, by, ease(MIN(256, (int)(e * 256 / T_TICK_DRAW))));
    }
    else if (e > 0)
    {
        int v = MIN(256, (int)(e * 256 / T_BOLT)) * pb >> 8;
        int bx = BATT_X + ART_BATT_BOLT_X, bby = by + ART_BATT_BOLT_Y;
        paint_mask(bx, bby, ART_BATT_BOLT_EDGE_W, ART_BATT_BOLT_EDGE_H,
                   art_batt_bolt_edge, C_ACCENT, v);
        paint_mask(bx, bby, ART_BATT_BOLT_W, ART_BATT_BOLT_H, art_batt_bolt, C_ONSEL, v);
    }
    long t0 = 70;               /* the title's start, the subtitle 60 ms on */
    if (c->again)
    {
        /* charging's texts and bolt going */
        int v = 256 - MIN(256, (int)(t * 256 / T_SWAP_OUT));
        if (v > 0)
        {
            big_title(charge_font, charge_title[CH_CHARGING], 140, mix(C_BG, C_FG, v));
            text((LCD_WIDTH - text_w(c->was, F_SUB)) / 2, 173, c->was, F_SUB,
                 mix(C_BG, C_MUTED, v));
            int bx = BATT_X + ART_BATT_BOLT_X, bby = by + ART_BATT_BOLT_Y;
            paint_mask(bx, bby, ART_BATT_BOLT_EDGE_W, ART_BATT_BOLT_EDGE_H,
                       art_batt_bolt_edge, C_ACCENT, v);
            paint_mask(bx, bby, ART_BATT_BOLT_W, ART_BATT_BOLT_H, art_batt_bolt, C_ONSEL, v);
        }
        t0 = T_SWAP_OUT;
    }
    int p = rise(t - t0);
    if (p)
        big_title(charge_font, charge_title[c->st], 140 + USB_RISE * (256 - p) / 256,
                  mix(C_BG, C_FG, p));
    const char *sub = c->st == CH_CHARGED ? "You can unplug your iPod" : c->pct;
    p = rise(t - t0 - 60);
    if (p)
        text((LCD_WIDTH - text_w(sub, F_SUB)) / 2, 173 + USB_RISE * (256 - p) / 256,
             sub, F_SUB, mix(C_BG, C_MUTED, p));
}

/* the level now; false if it did not change */
static bool charge_read(struct charge *c)
{
    int pct = clampi(rb->battery_level(), 0, 100);
    char s[8];
    rb->snprintf(s, sizeof(s), "%d%%", pct);
    int lvl = charge_full(pct) ? 256 : pct * 256 / 100;
    if (lvl == c->lvl && !rb->strcmp(s, c->pct))
        return false;
    rb->strlcpy(c->pct, s, sizeof(c->pct));
    c->lvl = lvl;
    return true;
}

/* until a button goes home; or it turns off */
static void charge_screen(void)
{
    if (rb->audio_status() & AUDIO_STATUS_PLAY)
        rb->audio_pause();
    /* dark as soon as unplugged it would be */
    rb->backlight_set_timeout_plugged(rb->global_settings->backlight_timeout);
    rb->viewportmanager_theme_enable(SCREEN_MAIN, false, NULL);
    rb->lcd_set_viewport(&vp_full);
    use_full();
    charge_font = rb->font_load(big_font_files[font_theme]);

    struct charge c = { .lvl = -1 };
    charge_read(&c);
    c.st = c.lvl >= 256 ? CH_CHARGED : CH_CHARGING;
    unsigned long t0 = NOW_US();
    bool up = false, dirty = true;
    bool armed = false;     /* the press that turned it off let go */
    bool lit_press = false; /* a button went down with the screen lit */
    bool off = false, asked = false;
    long poll = *rb->current_tick + HZ;
    for (;;)
    {
        long t = (long)((NOW_US() - t0) / 1000);
        bool moving = t < charge_len(&c);
        if (moving || dirty)
        {
            charge_frame(&c, moving ? t : charge_len(&c));
            rb->lcd_update();
            dirty = false;
        }
        boost(&up, moving);
        bool lit = rb->is_backlight_on(true);
        long b = moving ? rb->button_get(false) : rb->button_get_w_tmo(HZ);
        if (moving)
            rb->yield();
        if (!rb->button_status())
            armed = true;
        if (!rb->charger_inserted() && !asked)
        {
            /* power out: off, as it was asked to be */
            asked = true;
            rb->sys_poweroff();
        }
        if (b == SYS_POWEROFF)
        {
            if (!asked && !armed)
            {
                cancel_shutdown();  /* the same press, still held */
                continue;
            }
            off = true;
            break;
        }
        if (b & SYS_EVENT)
        {
            if (rb->default_event_handler(b) == SYS_USB_CONNECTED)
                break;
            dirty = true;
            continue;
        }
        if (b != BUTTON_NONE)
        {
            dirty = true;       /* the screen maybe asleep */
            long base = b & ~(BUTTON_REPEAT | BUTTON_REL);
            if (base & (BUTTON_SCROLL_FWD | BUTTON_SCROLL_BACK))
                continue;       /* the wheel only lights it */
            if (!(b & (BUTTON_REL | BUTTON_REPEAT)))
                lit_press = lit;
            else if ((b & BUTTON_REL) && lit_press)
                break;
            continue;
        }
        if (TIME_AFTER(*rb->current_tick, poll))
        {
            poll = *rb->current_tick + HZ;
            int was = c.st;
            int from = c.lvl;
            rb->strlcpy(c.was, c.pct, sizeof(c.was));
            if (charge_read(&c))
            {
                if (was == CH_CHARGING && c.lvl >= 256)
                {
                    c.st = CH_CHARGED;
                    c.again = true;
                    c.from = from;
                    t0 = NOW_US();
                    rb->backlight_on();
                }
                dirty = true;
            }
        }
    }
    boost(&up, false);
    if (charge_font >= 0)
        rb->font_unload(charge_font);
    charge_font = -1;
    rb->backlight_set_timeout_plugged(rb->global_settings->backlight_timeout_plugged);
    rb->viewportmanager_theme_undo(SCREEN_MAIN, false);
    /* off: the core's way, back home if it cannot */
    if (off)
        rb->default_event_handler(SYS_POWEROFF);
}

/* ---------- the core's splashes, as toasts ---------- */
/* The core's messages by what they ask of the user (its lang IDs). One
   given by its ID is found by it; one composed ("%s %s") by its start. */
static const struct { short id; char kind; } toast_kinds[] = {
    { LANG_CANCEL, TK_CANCEL },
    { LANG_TIMEOUT, TK_CANCEL },
    { LANG_WARNING_BATTERY_EMPTY, TK_EMPTY },
    { LANG_SETTINGS_SAVED, TK_DONE },
    { LANG_RESET_DONE_CLEAR, TK_DONE },
    { LANG_MARKED_PLAYED, TK_DONE },
    { LANG_MARKED_UNPLAYED, TK_DONE },
    { LANG_BOOKMARK_CREATE_SUCCESS, TK_DONE },
    { LANG_SETTINGS_LOADED, TK_DONE },
    { LANG_LANGUAGE_LOADED, TK_DONE },
    { LANG_KEYBOARD_LOADED, TK_DONE },
    { LANG_QUEUE_LAST, TK_DONE },
    { LANG_PLEASE_REBOOT, TK_WARN },
    { LANG_WARNING_BATTERY_LOW, TK_WARN },
    { LANG_DISK_FULL, TK_WARN },
    { LANG_COLOR_UNACCEPTABLE, TK_WARN },
    { LANG_PLUGIN_WRONG_VERSION, TK_WARN },
    { LANG_PLUGIN_WRONG_MODEL, TK_WARN },
    { LANG_REC_DIR_NOT_WRITABLE, TK_WARN },
    { LANG_FAILED, TK_ERROR },
    { LANG_READ_FAILED, TK_ERROR },
    { LANG_PLAYLIST_DIRECTORY_ACCESS_ERROR, TK_ERROR },
    { LANG_PLAYLIST_ACCESS_ERROR, TK_ERROR },
    { LANG_PLAYLIST_CONTROL_ACCESS_ERROR, TK_ERROR },
    { LANG_PLAYLIST_CONTROL_INVALID, TK_ERROR },
    { LANG_PLAYLIST_BUFFER_FULL, TK_ERROR },
    { LANG_PLUGIN_CANT_OPEN, TK_ERROR },
    { LANG_PLUGIN_ERROR, TK_ERROR },
    { LANG_OPEN_PLUGIN_NOT_A_PLUGIN, TK_ERROR },
    { LANG_FILE_NOT_FOUND, TK_ERROR },
    { LANG_FONT_LOAD_ERROR, TK_ERROR },
    { LANG_SHOWDIR_BUFFER_FULL, TK_ERROR },
    { LANG_FILETYPES_FULL, TK_ERROR },
    { LANG_BOOKMARK_CREATE_FAILURE, TK_ERROR },
    { LANG_WAIT, TK_WAIT },
    { LANG_SCANNING_DISK, TK_WAIT },
    { LANG_TAGCACHE_INIT, TK_WAIT },
    { LANG_BUILDING_DATABASE, TK_WAIT },
    { LANG_PLAYLIST_SEARCH_MSG, TK_WAIT },
    { LANG_PLAYLIST_INSERT_COUNT, TK_WAIT },
    { LANG_DB_COMMIT_WAIT, TK_WAIT },
    { LANG_CREATING, TK_WAIT },
};

/* the rest: what stays up while the core works is a wait, else news */
static int toast_kind(long id, const char *s, int ticks)
{
    for (unsigned i = 0; i < ARRAYLEN(toast_kinds); i++)
        if (id == toast_kinds[i].id)
            return toast_kinds[i].kind;
    if (id < 0)
        for (unsigned i = 0; i < ARRAYLEN(toast_kinds); i++)
        {
            const char *p = (const char *)rb->str(toast_kinds[i].id);
            size_t n = strcspn(p, "%");
            if (n >= 4 && !strncmp(s, p, n))
                return toast_kinds[i].kind;
        }
    return ticks ? TK_INFO : TK_WAIT;
}

/* the screen as the core had it, its viewport back after */
static struct viewport *toast_vp(void)
{
    struct viewport *last = rb->lcd_set_viewport(&vp_full);
    use_full();
    return last;
}

/* drawn at once, left up: the core redraws its screen when done */
static void toast_still(const struct toast *t)
{
    struct viewport *last = toast_vp();
    rb->lcd_scroll_stop();
    toast_draw(t, 0, 256);
    int h = toast_h(t) + TOAST_M;
    rb->lcd_update_rect(0, LCD_HEIGHT - h, LCD_WIDTH, h);
    rb->lcd_set_viewport(last);
    wait_shown = true;
}

/* over a core screen: in, held, out, the rows under it given back */
static void toast_block(const struct toast *t)
{
    static fb_data under[TOAST_SPAN * LCD_WIDTH];
    struct viewport *last = toast_vp();
    rb->lcd_scroll_stop();
    int y0 = LCD_HEIGHT - TOAST_SPAN;
    for (int j = 0; j < TOAST_SPAN; j++)
        rb->memcpy(&under[j * LCD_WIDTH], fb + (y0 + j) * fb_stride,
                   LCD_WIDTH * sizeof(fb_data));
    bool up = false;
    struct envelope e = toast_env(t->kind, NOW_US());
    for (;;)
    {
        unsigned long now = NOW_US();
        int dy, vis;
        bool on = toast_at(&e, now, &dy, &vis);
        for (int j = 0; j < TOAST_SPAN; j++)
            rb->memcpy(fb + (y0 + j) * fb_stride, &under[j * LCD_WIDTH],
                       LCD_WIDTH * sizeof(fb_data));
        if (on)
            toast_draw(t, dy, vis);
        rb->lcd_update_rect(0, y0, LCD_WIDTH, TOAST_SPAN);
        if (!on)
            break;
        bool moving = env_moving(&e, now);
        boost(&up, moving);
        if (moving)
            rb->yield();
        else
            rb->sleep(MAX(1, env_due(&e, now) * HZ / 1000));
    }
    boost(&up, false);
    rb->lcd_set_viewport(last);
}

/* the battery empty, the core shutting down: the charging screen's layout */
static void empty_screen(void)
{
    struct viewport *last = toast_vp();
    fill(0, 0, LCD_WIDTH, LCD_HEIGHT, C_BG);
    paint_mask(BATT_X, BATT_Y, ART_BATT_BODY_W, ART_BATT_BODY_H, art_batt_body, C_LINE, 256);
    paint_mask(BATT_X, BATT_Y, ART_BATT_SLIVER_W, ART_BATT_SLIVER_H, art_batt_sliver,
               C_EMPTY, 256);
    static const char sub[] = "Connect your iPod to charge it";
    int f = rb->font_load(big_font_files[font_theme]);
    big_title(f, "Battery empty", 140, C_FG);
    text((LCD_WIDTH - text_w(sub, F_SUB)) / 2, 173, sub, F_SUB, C_MUTED);
    rb->lcd_update();
    if (f >= 0)
        rb->font_unload(f);
    rb->backlight_on();
    rb->lcd_set_viewport(last);
}

bool shell_shutdown(void)
{
    if (!ready)
        return false;
    rb->lcd_scroll_stop();
    rb->backlight_off();
    return true;
}

/* a wait at boot, under the logo: what the core does, without its step
   count or trailing dots, and how far along when it knows; the commit's
   name in the words of Music's header */
#define BOOT_STATUS_Y   (BOOT_LOGO_Y + BOOT_LOGO_H + 22)
#define BOOT_BAR_W      120
static void boot_status(const char *s, int bar)
{
    char t[64];
    const char *commit = (const char *)rb->str(LANG_TAGCACHE_INIT);
    if (!rb->strncmp(s, commit, rb->strlen(commit)))
        s = "Updating library";
    rb->strlcpy(t, s, sizeof(t));
    for (char *p = t; *p; p++)
        if (*p == '[' || *p == '\n' || !rb->strncmp(p, "...", 3))
        {
            *p = '\0';
            break;
        }
    for (int n = rb->strlen(t); n > 0 && t[n - 1] == ' '; )
        t[--n] = '\0';
    use_full();
    int h = font_h[F_SUB] + 10 + BAR_H;
    fill(0, BOOT_STATUS_Y, LCD_WIDTH, h, C_BG);
    text((LCD_WIDTH - text_w(t, F_SUB)) / 2, BOOT_STATUS_Y, t, F_SUB, C_MUTED);
    if (bar != -1)
        w_bar((LCD_WIDTH - BOOT_BAR_W) / 2, BOOT_STATUS_Y + font_h[F_SUB] + 10,
              BOOT_BAR_W, BAR_H, 0, bar, 256, C_TRACK, C_ACCENT);
    rb->lcd_update_rect(0, BOOT_STATUS_Y, LCD_WIDTH, h);
}

bool shell_splash(int ticks, long id, const char *fmt, va_list ap)
{
    if (!ready && boot_up)
    {
        char b[160];
        rb->vsnprintf(b, sizeof(b), fmt, ap);
        boot_status(b, -1);
        if (ticks)
            rb->sleep(ticks);
        return true;
    }
    if (!ready)
        return false;
    char buf[160];
    rb->vsnprintf(buf, sizeof(buf), fmt, ap);
    int kind = toast_kind(id, buf, ticks);
    if (kind == TK_CANCEL)
        return true;    /* the screen it goes back to says it */
    if (kind == TK_EMPTY)
    {
        empty_screen();
        return true;
    }
    struct toast t = { .kind = kind, .icon = TI_KIND, .bar = -1 };
    toast_text(&t, buf);
    if (!ticks || kind == TK_WAIT)
        toast_still(&t);
    else if (live)
        toast_show(kind, TI_KIND, t.title, t.detail);
    else
        toast_block(&t);
    return true;
}

bool shell_splash_progress(int current, int total, const char *fmt, va_list ap)
{
    if (!ready && !boot_up)
        return false;
    char buf[160];
    rb->vsnprintf(buf, sizeof(buf), fmt, ap);
    if (!ready)
    {
        boot_status(buf, total > 0 ? current * 256 / total : BAR_UNKNOWN);
        return true;
    }
    struct toast t = { .kind = TK_WAIT, .icon = TI_KIND,
                       .bar = total > 0 ? current * 256 / total : BAR_UNKNOWN };
    toast_text(&t, buf);
    toast_still(&t);
    return true;
}

int shell_screen(bool now_playing)
{
    if (!ready)
    {
        setup();
        show();
        open_home();
        ready = true;
    }
    else
        show();
    if (now_playing && rb->audio_status())
        np_toggle(true);
    for (;;)
    {
        quit = false;
        run();
        plf_stop();
        sw_stop();
        if (charge_go)
        {
            /* back home from it, as from USB */
            charge_go = false;
            hide();
            charge_screen();
            show();
            open_home();
            continue;
        }
        if (usb_back)
        {
            /* the screen again as on the way in: settings were applied
               anew once unplugged */
            usb_back = false;
            hide();
            show();
            open_home();
        }
    }
}
