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

/* The interface's measurement: the sessions, the late frames, the
   freezes and the log they are written to. It owns that storage and the
   writers, and the counters the logic writes as it goes (stats.h).
   Nothing here reads or writes the interface's state. All of it runs
   on the main loop's thread. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/stats.h"
#include "shell/widgets.h"
#include "storage.h"
#include "codec_thread.h"   /* the codec thread's priority, in the frame log */
#include "buffering.h"

/* ---------- counters the logic writes ---------- */
/* the panels' walks, their slowest: one entry read, one walk's end
   (lists read again), the begin of a walk, and a slice's reads past
   the other kinds' files */
unsigned long sw_entry_max, sw_done_max, sw_begin_max, sw_skip_max;

bool art_decoding, dec_prev;     /* the loader is in a decode */
/* time spent drawing covers in the last two frames */
unsigned long us_art, art_prev;
/* the slowest scene node of the frame being drawn */
unsigned long node_worst_us;
int node_worst_kind;

/* from building a queue in silence to hearing it: the first buffering
   competes with whatever holds the disk (the boot update scan held it
   ~2 s on device before it learnt to pause) */
static long snd_req;        /* tick of the build; 0: nothing armed */
static int snd_n;
static unsigned long snd_last_ms;
/* [SND_SILENCE] from silence, [SND_OVER] over a playing track: the core
   empties a 49 MB buffer before it refills, so one start is dearer than
   the other by construction. A single ceiling over both says nothing */
static unsigned long snd_max_ms[2];
static unsigned long launch_last_ms;
static unsigned long launch_max_ms[2];     /* the queue made and started */
/* each start, the last ones kept: the last and the slowest alone do not
   tell a start from silence from one over a track, the drive up or down */
#define SND_KEPT 12
static struct snd_start {
    unsigned short up_s, ms, pass_ms;
    char how;               /* 'l'aunch, 'q'ueue made in the press, 'r'esume */
    bool over, disk;        /* a track played, the drive was up, as it began */
} snd_log[SND_KEPT], snd_now;

/* the journal's sound and launch paragraphs; the file they go in is
   art_log's */
void sound_log(int fd)
{
    if (snd_n)
        fdprintf(fd, "sound: %d starts, the press or the silence to the first sample: "
                     "last %lu ms, max %lu ms from silence, %lu ms over a track\n",
                     snd_n, snd_last_ms, snd_max_ms[SND_SILENCE], snd_max_ms[SND_OVER]);
    for (int i = MAX(0, snd_n - SND_KEPT); i < snd_n; i++)
    {
        const struct snd_start *s = &snd_log[i % SND_KEPT];
        fdprintf(fd, "  up=%us %s %s, drive %s: %u ms", s->up_s,
                     s->how == 'l' ? "launch" : s->how == 'r' ? "resume" : "queue",
                     s->over ? "over a track" : "from silence",
                     s->disk ? "up" : "down", s->ms);
        if (s->pass_ms)
            fdprintf(fd, ", its pass %u ms", s->pass_ms);
        fdprintf(fd, "\n");
    }
    if (launch_max_ms[SND_SILENCE] || launch_max_ms[SND_OVER])
        fdprintf(fd, "launch: the queue made and its track started under the opening: "
                     "last %lu ms, max %lu ms from silence, %lu ms over a track\n",
                     launch_last_ms, launch_max_ms[SND_SILENCE], launch_max_ms[SND_OVER]);
}

void snd_arm(char how)
{
    snd_req = current_tick;
    snd_now.how = how;
    snd_now.up_s = snd_req / HZ;
    snd_now.over = mixer_channel_status(PCM_MIXER_CHAN_PLAYBACK) == CHANNEL_PLAYING;
    snd_now.disk = storage_disk_is_active();
    launch_last_ms = 0;
}

bool snd_armed(void) { return snd_req != 0; }

/* armed half a minute ago and nothing played: a build no play followed */
bool snd_expired(void)
{
    return snd_req && TIME_AFTER(current_tick, snd_req + 30 * HZ);
}

void snd_drop(void) { snd_req = 0; }

/* the first sample: the start timed, kept, and done with */
void snd_heard(void)
{
    snd_last_ms = (current_tick - snd_req) * (1000 / HZ);
    unsigned long *sm = &snd_max_ms[snd_now.over ? SND_OVER : SND_SILENCE];
    if (snd_last_ms > *sm)
        *sm = snd_last_ms;
    snd_now.ms = MIN(snd_last_ms, 65535ul);
    snd_now.pass_ms = MIN(launch_last_ms, 65535ul);
    snd_log[snd_n % SND_KEPT] = snd_now;
    snd_n++;
    snd_req = 0;
}

/* the queue made and its track started took this long */
void snd_launch_ms(unsigned long ms)
{
    launch_last_ms = ms;
    unsigned long *lm = &launch_max_ms[snd_now.over ? SND_OVER : SND_SILENCE];
    *lm = MAX(*lm, launch_last_ms);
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

void load_note(int kind, bool up, unsigned long us)
{
    unsigned long *max = up ? &loadstats[kind].up_us : &loadstats[kind].down_us;
    loadstats[kind].n++;
    if (us > *max)
        *max = us;
}

/* the journal's list-loads paragraph */
void loads_log(int fd)
{
    fdprintf(fd, "list loads, slowest ms with the drive up / down as they began (loads):");
    for (int k = 0; k <= K_LANGS; k++)
        if (loadstats[k].n && load_names[k])
            fdprintf(fd, " %s %lu.%lu / %lu.%lu (%d);", load_names[k],
                         MS(loadstats[k].up_us), MS(loadstats[k].down_us), loadstats[k].n);
    fdprintf(fd, "\n");
}

int db_defers;              /* column loads the database made wait */
int db_regens;              /* times a scan's changes had the lists redone */
int ram_waits;              /* section lists that waited for its copy in RAM */
unsigned long ram_wait_max; /* the longest, us */
/* the drive woken, for the loop [DW_LOOP - 1] and for the user */
int disk_wakes[2];

/* ---------- frame statistics ---------- */
#define HITCH_US    40000   /* a frame later than this gets its breakdown logged */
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
#define WD_N    10
static struct wd {
    unsigned long work_us, up_s;
    char what[24];              /* the last session label at the time: a
                                   copy, an enter's is rewritten by the next */
    int view, audio;
    bool np, tk, disk, dec;
    bool db_disk;               /* the database's copy in RAM was not there */
    unsigned long buf_kb;
    struct seg s;               /* the pass cut up; input = handle + steps */
    unsigned long handle_us;    /* the buttons handled, alone */
    const char *watch;          /* the slowest watcher of the pass */
    unsigned long watch_us;
    unsigned long node_us;      /* the slowest node of the frame it drew */
    int node_kind;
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

void wd_watch(const char *name, unsigned long *t0)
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

/* a session is being measured: the screen is moving */
bool session_on(void)
{
    return cur_sess != NULL;
}

/* the pass begins: nothing watched yet, and the drive's state to tell a
   pass that woke it from one that found it up */
void wd_pass_begin(void)
{
    wd_ww_name = NULL;
    wd_ww_us = 0;
    wd_disk0 = storage_disk_is_active();
    wd_wakes0 = disk_wakes[0] + disk_wakes[1];
}

/* what home reads at start: the database's state, podcasts, the resume track */
unsigned long home_us[3];
unsigned long resume_us[2];  /* resume_find worst: playlist, tags */
struct queue_stat queue_stat;
/* walks for the episodes or the books: over every file, over those found */
unsigned fw_full, fw_cached;

const char *pending_what = "idle";
struct seg seg_prev, seg_cur;

void session_mark(const char *what) { pending_what = what; }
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
void cpu_frame_start(void)
{
    cpu_take(now_cpu);
    memcpy(now_irq_us, irq_us, sizeof now_irq_us);
    memcpy(now_irq_n, irq_count, sizeof now_irq_n);
}

void lcd_cpu_begin(void)
{
    cpu_take(lcd_cpu0);
    memcpy(lcd_irq0, irq_us, sizeof lcd_irq0);
}

/* lcd_update is over, after us microseconds. Our own thread's time is
   only counted when it gives the CPU away: it is what the others left. */
void lcd_cpu_end(unsigned long us)
{
    unsigned long d[MAXTHREADS + 1], others = 0;
    const char *names[MAXTHREADS + 1];
    int self = -1;
    for (int i = -1; i < MAXTHREADS; i++)
    {
        d[i + 1] = thread_cpu_us(i, &names[i + 1]) - lcd_cpu0[i + 1];
        if (names[i + 1] && !strcmp(names[i + 1], "main"))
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
        if (name && us > h->thief_us && strcmp(name, "main"))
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

void session_frame(unsigned long start_us, unsigned long draw_us)
{
    if (!cur_sess)
    {
        if (nsessions >= MAX_SESSIONS)
        {
            memmove(sessions, sessions + 1, sizeof(sessions[0]) * (MAX_SESSIONS - 1));
            nsessions--;
        }
        cur_sess = &sessions[nsessions++];
        memset(cur_sess, 0, sizeof(*cur_sess));
        strlcpy(cur_sess->what, pending_what, sizeof(cur_sess->what));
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
            h->audio = audio_status();
            h->pl_index = playlist_get_display_index();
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
    memcpy(frame_cpu, now_cpu, sizeof frame_cpu);
    memcpy(frame_irq_us, now_irq_us, sizeof frame_irq_us);
    memcpy(frame_irq_n, now_irq_n, sizeof frame_irq_n);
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

void wd_note(unsigned long work_us, unsigned long handle_us,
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
    w->up_s = current_tick / HZ;
    strlcpy(w->what, pending_what, sizeof(w->what));
    w->view = view;
    w->audio = audio_status();
    w->np = np;
    w->tk = tk;
    w->disk = storage_disk_is_active();
    w->db_disk = !tagcache_is_in_ram();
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
    w->node_us = node_worst_us;
    w->node_kind = w->s.draw ? node_worst_kind : -1;
    w->btn = btn;
}

void session_end(void)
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
#ifdef HAVE_THREAD_CPU_TIME
/* the frame is over: its lcd_update is the one a late frame reports */
void lcd_cpu_roll(void)
{
    lcd_prev = lcd_cur;
}
#endif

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
    struct tagcache_stat *ts = tagcache_get_stat();
    fdprintf(fd, "budget v2: freezes=%d freeze_worst_ms=%lu gap_max_ms=%lu"
                 " sound_starts=%d sound_silence_max_ms=%lu sound_over_max_ms=%lu"
                 " launch_silence_max_ms=%lu launch_over_max_ms=%lu"
                 " cover_wait_max_ms=%lu cover_late=%d ready_drops=%d"
                 " deferred=%d drive_resets=%d scan_last_ms=%ld\n",
                 wd_count, wd_worst / 1000, gap_worst / 1000,
                 snd_n, snd_max_ms[SND_SILENCE], snd_max_ms[SND_OVER],
                 launch_max_ms[SND_SILENCE], launch_max_ms[SND_OVER],
                 aw_max[1] / 1000, aw_late, ts->unready_count,
                 db_defers, resets, ts->scan_ticks * (1000 / HZ));
}

void write_log(void)
{
    int fd = open(ROCKBOX_DIR "/frames.txt", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return;
    fdprintf(fd, "frame log v1 (%s)\n", fonts_missing ?
                 "FONTS MISSING, UI font used" : "Red Hat Display");
    fdprintf(fd, "#  what           frames  span_ms  fps   max_gap_ms  draw_avg_ms  draw_max_ms  art_max_ms  decoding  slowest_node  text: one_call frame  cpu\n");
    for (int i = 0; i < nsessions; i++)
    {
        struct session *s = &sessions[i];
        int gaps = s->frames - 1;
        unsigned long fps10 = s->span_us ? (unsigned long)(10000000ull * gaps / s->span_us) : 0;
        unsigned long avg = s->draw_us / s->frames;
        fdprintf(fd, "%-2d %-14s %6d %8lu %3lu.%lu %8lu.%lu %9lu.%lu %10lu.%lu %8lu.%lu %9d  %s %lu.%lu  %lu.%lu %lu.%lu",
                     i, s->what, s->frames, s->span_us / 1000, fps10 / 10, fps10 % 10,
                     MS(s->max_gap_us), MS(avg), MS(s->max_draw_us), MS(s->art_max),
                     s->dec_frames, kind_name(s->node_kind), MS(s->node_max),
                     MS(s->text_max), MS(s->text_sum));
#ifdef HAVE_THREAD_CPU_TIME
        for (int k = 0; k < 3 && s->cpu_name[k]; k++)
            fdprintf(fd, "  %s %d%%", s->cpu_name[k], s->cpu_pct[k]);
#endif
        fdprintf(fd, "\n");
    }
    fdprintf(fd, "\nlate frames (gap > %d ms), ms: gap = draw + lcd_update + after + outside + input + update + get_time\n",
                 HITCH_US / 1000);
    for (int i = 0; i < nhitches; i++)
    {
        struct hitch *h = &hitches[i];
        fdprintf(fd, "#%d frame %d: %lu.%lu = %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu + %lu.%lu"
                         "  audio %x, track %d at %lu.%lus, covers %lu.%lu%s, buffer %lu/%lu MB%s",
                     h->session, h->frame, MS(h->gap), MS(h->s.draw), MS(h->s.lcd), MS(h->s.after),
                     MS(h->s.outside), MS(h->s.input), MS(h->s.update), MS(h->s.clock),
                     h->audio, h->pl_index, h->elapsed / 1000, h->elapsed / 100 % 10,
                     MS(h->art), h->dec ? ", decoding" : "",
                     h->buf_kb / 1024, (unsigned long)(buf_length() / (1024 * 1024)),
                     h->disk ? ", drive on" : "");
#ifdef HAVE_THREAD_CPU_TIME
        if (h->thief)
            fdprintf(fd, ", %s ran %lu.%lu, codec priority %d",
                         h->thief, MS(h->thief_us), h->codec_prio);
        const struct lcd_timing *lt = &h->lc.lt;
        fdprintf(fd, "\n    lcd: lock %lu.%lu, copy %lu.%lu, wait %lu.%lu (transfer %lu.%lu old",
                     MS(lt->lock_us), MS(lt->copy_us), MS(lt->wait_us), MS(lt->age_us));
        if (lt->hw_us)
            fdprintf(fd, ", ended %lu.%lu after queuing, irq %lu.%lu later)",
                         MS(lt->hw_us), MS(lt->lag_us));
        else
            fdprintf(fd, ", not seen ending, irq lag %lu.%lu)", MS(lt->lag_us));
        fdprintf(fd, ", setup %lu.%lu, mode %lu.%lu, queue %lu.%lu, unlock %lu.%lu",
                     MS(lt->setup_us), MS(lt->mode_us), MS(lt->queue_us),
                     MS(lt->unlock_us));
        fdprintf(fd, "\n    during lcd_update:");
        for (int k = 0; k < 3 && h->lc.name[k]; k++)
            fdprintf(fd, "%s %s %lu.%lu", k ? "," : "", h->lc.name[k], MS(h->lc.us[k]));
        fdprintf(fd, "; interrupts %lu.%lu", MS(h->lc.irq_us));
        fdprintf(fd, "\n    gap interrupts %lu.%lu", MS(h->irq_total_us));
        if (h->irq_top >= 0)
            fdprintf(fd, " (%s %d: %lu.%lu in %lu)", irq_name(h->irq_top), h->irq_top,
                         MS(h->irq_top_us), h->irq_top_n);
        fdprintf(fd, ", cpu %ld MHz", h->cpu_hz / 1000000);
#endif
        fdprintf(fd, "\n");
    }
    if (!nhitches)
        fdprintf(fd, "none\n");
    fdprintf(fd, "\nfreezes (one loop pass > %lu ms, input included): %d since boot\n",
                 WD_US / 1000, wd_count);
    for (int i = 0; i < WD_N; i++)
    {
        struct wd *w = &wds[i];
        if (!w->work_us)
            continue;
        fdprintf(fd, "up=%lus %lu.%lu ms after \"%s\", view %d%s%s, audio %x, buffer %lu MB%s%s%s\n",
                     w->up_s, MS(w->work_us), w->what, w->view,
                     w->np ? ", NP" : "", w->tk ? ", transition" : "",
                     w->audio, w->buf_kb / 1024,
                     w->woke == 2 ? ", drive woken by the loader during the pass"
                     : w->woke ? ", drive woken by the pass" : w->disk ? ", drive on" : "",
                     w->dec ? ", decoding" : "",
                     w->db_disk ? ", database on the disk" : "");
        fdprintf(fd, "    handle %lu.%lu, steps %lu.%lu, update %lu.%lu, clock %lu.%lu, draw %lu.%lu, lcd %lu.%lu, after %lu.%lu",
                     MS(w->handle_us), MS(w->s.input - w->handle_us),
                     MS(w->s.update), MS(w->s.clock),
                     MS(w->s.draw), MS(w->s.lcd), MS(w->s.after));
        if (w->node_kind >= 0)
            fdprintf(fd, "; slowest node %s %lu.%lu", kind_name(w->node_kind),
                         MS(w->node_us));
        if (w->watch)
            fdprintf(fd, "; slowest watcher %s %lu.%lu", w->watch, MS(w->watch_us));
        if (w->btn)
            fdprintf(fd, "; btn %lx", (unsigned long)w->btn);
        fdprintf(fd, "\n");
    }
    art_log(fd);
    fdprintf(fd, "home: database state %lu.%lu ms, podcasts %lu.%lu ms, resume %lu.%lu ms (playlist %lu.%lu, tags %lu.%lu worst)\n",
                 MS(home_us[0]), MS(home_us[1]), MS(home_us[2]),
                 MS(resume_us[0]), MS(resume_us[1]));
    fdprintf(fd, "queue: %d rows read, %d of them from the playlist's file (slowest read "
                 "%lu.%lu ms), slowest step %lu.%lu ms; %d passes over the database (a path "
                 "it does not hold as written, or no copy of it in RAM)\n",
                 queue_stat.rows, queue_stat.from_file, MS(queue_stat.read_us),
                 MS(queue_stat.step_us), queue_stat.passes);
    fdprintf(fd, "walks (podcasts, books): %u over every file, %u over those found\n",
                 fw_full, fw_cached);
    fdprintf(fd, "walk slowest: entry %lu.%lu ms, end %lu.%lu ms, begin %lu.%lu ms\n",
                 MS(sw_entry_max), MS(sw_done_max), MS(sw_begin_max));
    unsigned long cmds = 0, cmd_avg = 0, cmd_max = 0, cmd_yields = 0;
#ifdef SIMULATOR
    int wakes = 0, resets = 0;
#else
    int wakes = ata_wake_count(), resets = ata_reset_count();
    ata_command_stats(&cmds, &cmd_avg, &cmd_max, &cmd_yields);
#endif
    fdprintf(fd, "walk slowest read past other files: %lu.%lu ms\n", MS(sw_skip_max));
    fdprintf(fd, "drive: %d wakes since boot (by the loader: %d for the loop, %d as the "
                 "user came back), last %d ms; %d error resets\n",
                 wakes, disk_wakes[DW_LOOP - 1], disk_wakes[DW_USER - 1],
                 (int)(storage_spinup_time() * (1000 / HZ)), resets);
    fdprintf(fd, "drive commands: %lu, %lu.%lu ms each on average, %lu.%lu ms at most; "
                 "%lu yields waiting for the drive past the 2 ms polled on the spot\n",
                 cmds, MS(cmd_avg), MS(cmd_max), cmd_yields);
    budget_log(fd, resets);
#ifndef SIMULATOR
    /* who answered the plugs so far, this one's still under way */
    usb_handover_log(fd);
#endif
    close(fd);
}
