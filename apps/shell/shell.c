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
#include "shell/clock.h"
#include "shell/diskuse.h"
#include "shell/eq.h"
#include "shell/chrome.h"
#include "shell/toast_art.h"
#include "shell/grid.h"
#include "shell/queue.h"
#include "shell/npdraw.h"
#include "shell/rows.h"
#include "shell/keyboard.h"
#include "shell/legal.h"
#include "shell/trackinfo.h"
#include "shell/usbscreen.h"
#include "shell/shell_internal.h"
#include "shell/art.h"
#include "shell/layout.h"
#include "shell/loaders.h"
#include "shell/playlists.h"
#include "shell/stats.h"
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
void boost(bool *up, bool on)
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

/* ---------- screen ---------- */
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

/* a path's last part; the whole of it without a slash: a track being
   loaded has an empty path for a moment (a NULL + 1 crashed Now Playing
   in the simulator) */
const char *leaf_name(const char *path)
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
#ifndef SIMULATOR
unsigned char disk_wake_want;
#endif
int disk_wakes[2];
/* from building a queue in silence to hearing it: the first buffering
   competes with whatever holds the disk (the boot update scan held it
   ~2 s on device before it learnt to pause) */
static long snd_req;        /* tick of the build; 0: nothing armed */
int snd_n;
static unsigned long snd_last_ms;
unsigned long snd_max_ms;
static unsigned long launch_last_ms;
unsigned long launch_max_ms;        /* the queue made and started */
/* each start, the last ones kept: the last and the slowest alone do not
   tell a start from silence from one over a track, the drive up or down */
#define SND_KEPT 12
static struct snd_start {
    unsigned short up_s, ms, pass_ms;
    char how;               /* 'l'aunch, 'q'ueue made in the press, 'r'esume */
    bool over, disk;        /* a track played, the drive was up, as it began */
} snd_log[SND_KEPT], snd_now;

/* the journal's sound and launch paragraphs: their counters are the
   shell's own, the file they go in is art_log's */
void sound_log(int fd)
{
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

static void snd_arm(char how)
{
    snd_req = *rb->current_tick;
    ui.art_hold = true;         /* the first buffering has the drive */
    snd_now.how = how;
    snd_now.up_s = snd_req / HZ;
    snd_now.over = rb->mixer_channel_status(PCM_MIXER_CHAN_PLAYBACK) == CHANNEL_PLAYING;
    snd_now.disk = storage_disk_is_active();
    launch_last_ms = 0;
}



/* ---------- data ---------- */
/* four of lists, and a context menu one deeper than the last */
struct column cols[MAX_LEVELS];
struct arena arenas[MAX_LEVELS];
struct header hdrs[MAX_LEVELS];
int depth;           /* current level */
bool cols_busy;      /* a column is being loaded: no art prefetch */

/* the screens and overlays, all of them; shell_internal.h names them */
struct shell_ui ui = { .section = H_MUSIC };

static struct item root_items[] = {
    { .name = "Artist" }, { .name = "Album" }, { .name = "Genre" }, { .name = "Recent" },
};
static const char *const root_ctx[] = { "by artist", "by album", "by genre",
                                        "recently played" };

/* ---------- context menus ---------- */
#define MENU_SEP_H  9
static struct item menu_items[MENU_MAX];    /* the browser's menu */
static struct item qm_items[MENU_MAX];      /* Up next's */
struct column qmcol;
int qm_p;            /* 0..256, how far it is open, linear */
static int qm_from;
static unsigned long qm_t0;
int qm_k;            /* the Up next row it is for */
static int qm_ep = -1;      /* its episode's database entry, -1 none */

/* Up next's menu, a row lifted, a rating being set: all let go */
void qm_reset(void)
{
    ui.qm_open = ui.rate_edit = false;
    if (lift.c == &qcol)
        lift.c = NULL;
    qm_p = 0;
}

static bool qm_ep_done;     /* that episode counts as played */
struct liftrow lift;
int rate_v;          /* 0..10, half stars */

/* ---------- home ---------- */
const char *const home_names[H_COUNT] = {
    "Now Playing", "Music", "Podcasts", "Audiobooks", "Playlists", "Settings",
};
struct column hcol;              /* the home menu */
static struct item home_items[H_COUNT];
static int home_ent[H_COUNT];           /* row -> entry: Now Playing drops out
                                           when nothing plays nor can resume */
bool resume_ok;
static bool resume_pending, resume_scan;
char resume_path[MAX_PATH];
static uint32_t resume_key, resume_show;
struct mp3entry resume_id3;     /* its tags, valid with resume_ok */
static int lib_albums, lib_artists, lib_tracks;
int n_playlists;
struct podpanel pod;
struct bookpanel bk;
static char pod_art_path[MAX_PATH];     /* an episode of the show listed */
static const char *soon_ctx, *soon_count;   /* what an empty page says */
static bool soon_db;    /* Podcasts' or Audiobooks' list waits on the database */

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
const struct prow fx_rows[] = {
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
static struct pstate pst[2];
int edit_p;          /* 0..256, row opening while the slider has the wheel */
static struct tween tw_edit;    /* edit_p, sampled once a frame */

void *arena_items(struct arena *a, size_t n)
{
    size_t need = n * sizeof(struct item);
    if (a->items_used + need + a->str_used > a->size)
        return NULL;
    void *p = a->base + a->items_used;
    a->items_used += need;
    return p;
}

const char *arena_str(struct arena *a, const char *s)
{
    size_t n = rb->strlen(s) + 1;
    if (a->items_used + a->str_used + n > a->size)
        return NULL;
    a->str_used += n;
    char *d = a->base + a->size - a->str_used;
    rb->memcpy(d, s, n);
    return d;
}

int cmp_name(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    return rb->strcasecmp(x->name, y->name);
}

int cmp_track(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    if (x->sort != y->sort)
        return x->sort - y->sort;
    return rb->strcasecmp(x->name, y->name);
}

/* a genre's tracks: by artist and album, then in album order */
int cmp_genre_track(const void *a, const void *b)
{
    const struct item *x = a, *y = b;
    int r = rb->strcasecmp(x->sub ? x->sub : "", y->sub ? y->sub : "");
    return r ? r : cmp_track(a, b);
}

/* one tag of the entry the search stands on; "<Untagged>" counts as none */
bool entry_tag(struct tagcache_search *tcs, int tag, char *buf, long n)
{
    return tcs->idx_id >= 0 && rb->tagcache_retrieve(tcs, tcs->idx_id, tag, buf, n)
           && buf[0] && buf[0] != '<';
}




struct addtrk addt;

/* level 1's more: a playlist's tracks, some 160 bytes each; Add Tracks'
   picks while the library is browsed for them */
#define PLTRACKS_MEM (1u << 20)

bool addt_on(void) { return addt.on; }

int at_find(const char *file)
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
struct acnt *at_cnt(uint32_t id)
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
uint32_t at_cid(const struct column *c, int k)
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


/* ---------- Add Tracks: the selection listed ---------- */
/* Review Selection lists the tracks checked, in the order they were. The
   rows point at the picker's own paths, which stand while it is open, and
   are named a block at a time as they show, as the queue's rows are: one
   database pass a block, and the names made so far go when the memory
   runs short. */
#define RV_BLOCK    32
#define RV_ROW_STR  512     /* a row's name, title and artist, at most */
void review_fill(struct column *c, int k)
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
bool rc_prev(const struct column *c, int k)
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
void col_place(struct column *c, int s);
void header_for(int d);
bool load_column(struct column *c);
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

/* the journal's list-loads paragraph, likewise */
void loads_log(int fd)
{
    rb->fdprintf(fd, "list loads, slowest ms with the drive up / down as they began (loads):");
    for (int k = 0; k <= K_LANGS; k++)
        if (loadstats[k].n && load_names[k])
            rb->fdprintf(fd, " %s %lu.%lu / %lu.%lu (%d);", load_names[k],
                         MS(loadstats[k].up_us), MS(loadstats[k].down_us), loadstats[k].n);
    rb->fdprintf(fd, "\n");
}

/* the art loader prefetches from the list on screen: not while it is
   half built, which it is while the database reads yield */

/* The RAM copy is out from the commit until it is reloaded: a search
   opened then reads the indexes on disk, against the indexer's own
   reads and writes, and one column load so held handle() 15.4 s on
   device. (A search opened on the copy before that pins it: the
   commit waits, the search stays in RAM.) Such a column waits empty
   instead, and db_watch redoes it the moment the copy is back. */
static bool db_cols_wait;
int db_defers;              /* for the journal */

static bool db_blocked(void)
{
    struct tagcache_stat *st = rb->tagcache_get_stat();
    return st && !st->ramcache && (st->updating || st->commit_step > 0);
}

bool load_column(struct column *c)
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
const char *prow_label(const struct prow *p)
{
    return p->text ? p->text : (const char *)rb->str(p->lang);
}

bool set_is(const struct settings_list *s, uint32_t f) { return (s->flags & f) == f; }
/* int and sound settings slide; bools switch; the rest show their value */
bool set_slides(const struct settings_list *s)
{
    return set_is(s, F_INT_SETTING) || set_is(s, F_T_SOUND);
}

bool row_slides(const struct prow *p, const struct settings_list *s)
{
    return p->kind == P_SETTING && !p->steps && set_slides(s);
}

bool panel_slider(const struct column *c, int k)
{
    return c->kind == K_PANEL && row_slides(&c->ps->rows[k], c->ps->set[k]);
}

/* ---------- rows ---------- */
bool row_is_header(const struct column *c, int k)
{
    return (c->kind == K_PANEL && c->ps->rows[k].kind == P_HEADER)
           || (c->kind == K_MENU && c->items[k].sort == MA_SEP);
}

/* rows with a line under their label are two lines high: a menu's with
   a value, Battery's switch with what it is for */
bool row_tall(const struct column *c, int k)
{
    if (c->kind == K_PANEL)
        return c->ps->rows[k].kind == P_SETTING && c->ps->rows[k].off == OFF_BIG_BATT;
    return c->kind == K_MENU && (c->items[k].sort == MA_PAUSE || c->items[k].sort == MA_RATING);
}

/* how much the selection box covers row k at the animated position */
int row_cover(const struct column *c, int k)
{
    int d = k * 256 - c->pos;
    if (d < 0) d = -d;
    return row_is_header(c, k) ? 0 : clampi(256 - d, 0, 256);
}

/* how open row k's margins are, 0..256, eased: the closing row runs the
   opening's curve backwards */
int row_open(const struct column *c, int k)
{
    if (k == c->open_row) return ease(tw_lin(&c->open_tw, now_us));
    if (k == c->close_row) return ease(tw_lin(&c->close_tw, now_us));
    return 0;
}

/* albums, shows, the episodes under way, books, playlists with their
   tracks and a genre's tracks lead their rows with their cover: two-line
   rows, whether they have a detail */
bool thumbs_in(const struct column *c)
{
    return c->kind == K_ALBUMS || c->kind == K_SHOWS || (c->kind == K_EPISODES && !c->show)
           || c->kind == K_PLAYLISTS || c->kind == K_PLTRACKS || c->kind == K_BOOKS
           || c->kind == K_QUEUE || c->recent
           || (c->kind == K_TRACKS && c->nfilt && c->filt_tag[0] == tag_genre);
}
static bool tall_rows(const struct column *c) { return c->two || thumbs_in(c); }
static int row_base(const struct column *c) { return tall_rows(c) ? ROW2_H : ROW_H; }
int row_sel(const struct column *c) { return tall_rows(c) ? ROW2_SEL_H : ROW_SEL_H; }

/* the selected height of row k */
int row_sel_k(const struct column *c, int k)
{
    return row_tall(c, k) ? ROW2_SEL_H : row_sel(c);
}

/* Podcasts' In Progress row: the episodes under way, across the shows */
bool ip_row(const struct column *c, int k)
{
    return c->kind == K_SHOWS && k == 0 && c->count && c->items[0].sort < 0;
}
/* In Progress's list: its first two rows' covers are its row's stack */
bool ip_list(const struct column *c)
{
    return c->kind == K_EPISODES && !c->show;
}

/* Recent: the previous queue's row ends on a gap, a rule midway, that
   parts it from the albums; Podcasts: In Progress's, from the shows */
#define PQ_GAP 16
int pq_gap(const struct column *c, int k)
{
    return k == 0 && c->count > 1 && (rc_prev(c, 0) || ip_row(c, 0)) ? PQ_GAP : 0;
}

int row_h(const struct column *c, int k)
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

void select_row(struct column *c, int s)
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
/* the order of the kinds is the order they are drawn in, bottom to top */
enum nkind { ND_HOME, ND_HPANEL, ND_HDR, ND_LIST, ND_TITLE, ND_STACK, ND_BART, ND_VIEW,
             ND_SHEET, ND_NPMETA, ND_NPPROG, ND_NPCHIPS, ND_ART, ND_QUEUE, ND_QS, ND_SB,
             ND_KINDS };
const char *kind_name(int k)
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

static const short tk_total[] = { 0, 400, 400, 300, 230, 360, 260, 260,
                                  200, 200, 360, 400, 400, 260, 260,
                                  300, 300 };

/* Add Tracks replaces the playlist wholesale: nothing on the two sides
   names the same thing, so nothing pairs; the status bar alone stays */
static bool tk_unpaired(int id)
{
    return (ui.tkind == TK_ADDT_OPEN || ui.tkind == TK_ADDT_CLOSE)
           && NKIND(id) != ND_SB;
}

enum fxrole { FX_PAIR, FX_IN, FX_OUT };
/* off: the missing end of a one-sided node is synthesized from its own
   rect, projected just past the right edge, instead of a preset constant */
struct fx { short delay, dur, dx, dy; unsigned char fade, stagger, off; };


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
bool pend_on;

struct mp3entry *shown_id3(void)
{
    return pend_on ? &pend_id3 : playing_id3();
}

/* the quick screen, a band over everything, in two pages: Light, Sleep
   and, while there is playback, Audio Effects; then those, two by two:
   the Equalizer, Bass Depth, Ear Fatigue Reduction and Volume Leveling */
#define QS_H        64
#define QS_FX_H     112
static int qs_h(void) { return ui.qs_page ? QS_FX_H : QS_H; }
static struct envelope vol_env = { 0, 0, T_VOL_SHOW, T_VOL_FADE };
bool vol_shown;

/* lookup dropped: playback never moved */
void seek_cancel(void)
{
    ui.seek_on = false;
    ui.seek_hold = 0;
}


void go(int kind, const char *what)
{
    ui.tkind = kind;
    ui.tk_t0 = NOW_US();
    ui.tk_on = true;
    if (kind == TK_VIEW_OPEN)
        ui.view_push = ui.view == V_INFO;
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
    if (ui.home_on || ui.view || art_at(depth) || !c->count)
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
    bool playing = ui.tk_on && (ui.tkind == TK_PLAY || ui.tkind == TK_UNPLAY);

    /* the keyboard is a screen over anything, Now Playing too; so is a
       track's info opened from Up next */
    if (ui.view == V_KB || (ui.view == V_INFO && ui.np_open))
    {
        /* keyed by the view: a view replacing another (the quick
           screen's Equalizer over Track Info) must not pair with it */
        nd(out, &n, NID(ND_VIEW, ui.view), false)->band.view = ui.view;
        /* the quick screen opens over Track Info as anywhere else */
        if (ui.view == V_INFO && ui.qs_open)
        {
            p = nd(out, &n, NID(ND_QS, 0), false);
            p->band.rely = LCD_HEIGHT - qs_h();
        }
        nd(out, &n, NID(ND_SB, 0), false)->sb.w = LCD_WIDTH;
        return n;
    }
    /* the browser is not part of Now Playing: under the sheet it is
       covered anyway, and starting playback sends it off to the left */
    if (!ui.np_open && ui.home_on)
    {
        p = nd(out, &n, NID(ND_HOME, 0), false);
        p = nd(out, &n, NID(ND_HPANEL, 0), false);
        p = nd(out, &n, NID(ND_TITLE, 0), false);
        p->title.home = true;
        home_label_at(hcol.sel, &p->title.x, &p->title.y);
    }
    else if (!ui.np_open && ui.view)
        nd(out, &n, NID(ND_VIEW, ui.view), false)->band.view = ui.view;
    else if (!ui.np_open)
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
    if (ui.np_open && !playing)
    {
        p = nd(out, &n, NID(ND_SHEET, 0), false);
        p->sheet.py = SB_H;
    }
    if (ui.np_open)
    {
        /* on the way out the cover keeps its own id and stops following the
           sheet: unpaired and still, it fades where it sits instead of
           flying to the browser's slot above a sheet that hides everything */
        p = nd(out, &n, NID(ND_ART, ui.art_rides ? 1 : 0), !ui.art_rides);
        p->rect.x = 16; p->rect.y = 8; p->rect.w = 112; p->rect.h = 112;
        np_cover(&p->rect.key, &p->rect.ukey, &p->rect.seek);
    }
    else if (ui.home_on)
    {
        /* Now Playing's panel holds the cover, which flies into the sheet
           when it opens; it slides and fades with the menu's position */
        if (hcol.count && home_ent[0] == H_NP && hcol.pos < 256)
        {
            p = nd(out, &n, NID(ui.art_rides ? ND_BART : ND_ART, 0), false);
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
    else if (!ui.view && art_at(depth))
    {
        p = nd(out, &n, NID(ui.art_rides ? ND_BART : ND_ART, 0), false);
        art_rect(depth, &p->rect.x, &p->rect.y, &p->rect.w, &p->rect.h);
        art_of_level(depth, &p->rect.key, &p->rect.seek, &p->rect.ukey);
    }
    else if (!ui.view && ui.art_fly)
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
    if (ui.np_open)
    {
        static const short rely[3] = { 8, 132, 172 };
        for (int i = 0; i < 3; i++)
        {
            p = nd(out, &n, NID(ND_NPMETA + i, 0), true);
            p->band.rely = rely[i];
        }
    }
    if (ui.q_open)
    {
        p = nd(out, &n, NID(ND_QUEUE, 0), true);
        p->rect.x = 0;
    }
    if (ui.qs_open)
    {
        p = nd(out, &n, NID(ND_QS, 0), false);
        p->band.rely = LCD_HEIGHT - qs_h();
    }
    p = nd(out, &n, NID(ND_SB, 0), false);
    p->sb.w = ui.np_open || ui.view ? LCD_WIDTH : ui.home_on ? HPANEL_X : sb_width(depth);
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
            if (ui.np_open || ui.view_push)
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
bool cap_held;       /* the scene on screen is already captured */

void scene_capture(void)
{
    static struct node tmp[SCENE_MAX];
    if (cap_held)
        return;
    int nt = scene_build(tmp);
    if (ui.tk_on)
    {
        int ms = (int)((NOW_US() - ui.tk_t0) / 1000);
        for (int i = 0; i < nt; i++)
        {
            int j = scene_find(sc_b, n_b, tmp[i].id);
            if (j < 0)
                continue;       /* not on screen yet: as built */
            int k = tk_unpaired(tmp[i].id) ? -1 : scene_find(sc_a, n_a, tmp[i].id);
            struct fx f = fx_for(tmp[i].id, k >= 0 ? FX_PAIR : FX_IN, ui.tkind);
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

int vol_vis(void)
{
    int in, vis;
    if (!vol_shown)
        return 0;
    env_at(&vol_env, now_us, &in, &vis);
    return vis;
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

/* MENU held belongs to the quick screen: a screen that sees it declines
   its own MENU. The other three are the browser's own long presses. */
bool menu_long;
static bool play_long, sel_long, ep_press;


/* the wheel's own acceleration: notches this event is worth, more the
   faster it turns; 1 turned slowly */
int wheel_notches(void)
{
#ifdef HAVE_WHEEL_ACCELERATION
    return MAX(1, button_apply_acceleration(button_get_data()));
#else
    return 1;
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
                text_a(tx, TITLE_Y, home_names[ui.section], F_TITLE, mix(C_FG, C_MUTED, q),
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
            if (!(ui.tk_on && (ui.tkind == TK_VIEW_OPEN || ui.tkind == TK_VIEW_CLOSE)))
                fill(0, py, LCD_WIDTH, LCD_HEIGHT - py, C_BG);
            ui.cur_py = py;
            break;
        }
        case ND_BART:
        case ND_ART:
        {
            /* a pair with one end on the browser and the other on the
               sheet is measured from where the sheet comes to rest:
               riding the sheet while it moves would make the cover
               chase a target and dip on its way */
            int base = a->rel && b->rel ? ui.cur_py : SB_H;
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
            int cut = a->id == NID(ND_ART, 1) ? ui.cur_py : -LCD_HEIGHT;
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
            int base = a->rel && b->rel ? ui.cur_py : SB_H;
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
            draw_queue(lerp(a->rect.x, b->rect.x, p), ui.cur_py);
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
    ui.cur_py = SB_H;
    us_art = 0;
    node_worst_us = 0;
    node_worst_kind = -1;
    text_max_us = text_sum_us = 0;
    n_b = scene_build(sc_b);
    {
        int ta = scene_find(sc_a, n_a, NID(ND_TITLE, 0));
        int tb = scene_find(sc_b, n_b, NID(ND_TITLE, 0));
        title_morph = ui.tk_on && ta >= 0 && tb >= 0
                      && sc_a[ta].title.home != sc_b[tb].title.home;
        sets_morph = ui.tk_on && ta >= 0 && tb >= 0 && subtitled()
                     && !sc_a[ta].title.home && !sc_b[tb].title.home
                     && sc_a[ta].title.d + sc_b[tb].title.d == 1;
        stack_pair = 0;
        for (int k = 0; ui.tk_on && k < 2; k++)
            if (scene_find(sc_a, n_a, NID(ND_STACK, k)) >= 0
                && scene_find(sc_b, n_b, NID(ND_STACK, k)) >= 0)
                stack_pair |= 1 << k;
    }

    scr_frame_begin();
    int ms = (int)((now_us - ui.tk_t0) / 1000);
    /* the layers are the kinds, in enum nkind's order, during a transition
       as after it. What leaves sits no higher than the lowest node that
       arrives, so it slips under it instead of fading over it */
    int low = ND_KINDS;
    for (int i = 0; ui.tk_on && i < n_b; i++)
        if (scene_find(sc_a, n_a, sc_b[i].id) < 0)
            low = MIN(low, NKIND(sc_b[i].id));
    for (int kind = 0; kind < ND_KINDS; kind++)
    {
        if (!ui.tk_on)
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
            struct fx f = fx_for(a->id, FX_OUT, ui.tkind);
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
            struct fx f = fx_for(b->id, j >= 0 ? FX_PAIR : FX_IN, ui.tkind);
            int p = ease(clampi((ms - f.delay) * 256 / f.dur, 0, 256));
            struct node in = j >= 0 ? sc_a[j] : *b;
            if (j < 0)
                node_delta(&in, &f);
            draw_node(&in, b, p, j < 0 && f.fade ? p : 256,
                      ms - f.delay, j < 0 ? f.stagger : 0);
        }
    }
    if (!ui.tk_on)
        scr_frame_end();
}

/* ---------- navigation ---------- */
static void header_base(int d);
/* a level's header; where rows are checked, how many are in the count's
   place */
void header_for(int d)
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
        set_header(d, titled(d) && ui.section == H_SETTINGS ? "" : soon_ctx, "", soon_count);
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

void start_level(int to, const char *what)
{
    scene_capture();
    int from = depth;
    depth = to;
    go(to > from ? TK_IN : TK_OUT, what);
}

void reset_column(struct column *n, int level)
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

/* the interface owns the screen: show() sets it, hide() clears it */
bool shell_up;
static bool live;           /* the loop has the screen; a toast over a core
                               screen holds the core's thread instead */
static bool wait_shown;     /* a wait drawn over the frame: the next one clears it */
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

void makeup_to(int cb)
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
const struct settings_list *prow_setting(const struct prow *p)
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
void setting_step(const struct settings_list *s, int dir, int notches)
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

static void ep_write(int idx, bool played)
{
    rb->tagcache_update_numeric(idx, tag_playcount, played);
    rb->tagcache_update_numeric(idx, tag_lastelapsed, 0);
    rb->tagcache_update_numeric(idx, tag_lastoffset, 0);
}

void col_place(struct column *c, int s)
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
    else if (depth > 0 && ui.np_open)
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
    return changed && ui.home_on;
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
    return changed && ui.home_on;
}

/* between reads, the playing book's rows follow playback: its chapters'
   states, its time left. True when the screen changed. */
static bool book_live(void)
{
    struct mp3entry *cur = playing_id3();
    if (!cur || ui.home_on || ui.section != H_BOOKS || book_live_at(&bcol, cur) < 0)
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
    if (!cur || ui.home_on || ui.section != H_PODCASTS || c->kind != K_EPISODES)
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
bool launch_job(void)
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
    ui.art_hold = false;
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
    ui.art_rides = false;      /* the cover flies in, it does not ride */
    ui.art_fly = art_fly_ok();
    scene_capture();
    ui.np_open = true;
    ui.np_quick = false;
    seek_cancel();
    ui.q_open = false;
    qm_reset();
    vol_shown = false;
    go(TK_PLAY, "play");
}

/* chapter k of bcol's book, from where it was left when it is under
   way, else from its start. In the file playing that is a seek;
   otherwise the book becomes the playlist, Now Playing opening over the
   list when anim */
void book_start(int k, bool anim)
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
void cat_filters(const struct column *c, int k, struct column *n)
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
void pl_path(const struct item *it, char *buf, size_t n)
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
    ui.section = H_MUSIC;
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
void tick(void)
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
        if (!session_on())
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
    ui.section = H_PLAYLISTS;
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
    ui.qm_open = open;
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
            if (!ui.rate_edit)
                rate_v = id3 ? clampi(id3->rating, 0, 10) : 0;
            else if (id3 && id3->tagcache_idx)
            {
                id3->rating = rate_v;
                rb->tagcache_update_numeric(id3->tagcache_idx - 1, tag_rating, rate_v);
            }
            ui.rate_edit = !ui.rate_edit;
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
        ui.editing = !ui.editing;
        tw_go(&tw_edit, ui.editing ? 256 : 0, NOW_US(), T_EDIT);
        if (!ui.editing)
            rb->settings_save();
        session_end();
        session_mark(ui.editing ? "edit open" : "edit close");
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
    if (ui.np_open == open)
        return;
    /* the level underneath shows the cover, as a cover of its own or in
       the selected row's thumbnail: closing is the opening flight played
       backwards, with no sheet. Otherwise the sheet slides down and
       wipes the cover on its way. */
    ui.art_fly = art_fly_ok();
    bool fly = !open && !ui.home_on && (art_at(depth) || ui.art_fly);
    ui.art_rides = !open && !fly;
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
    ui.np_open = open;
    ui.np_quick = false;
    seek_cancel();
    ui.q_open = false;
    qm_reset();
    vol_shown = false;
    if (!fly)
        go(open ? TK_NP_OPEN : TK_NP_CLOSE, open ? "np open" : "np close");
    if (!open && ui.home_on)
        home_refresh();     /* playback may have stopped meanwhile */
    if (!open)
        book_live();        /* a chapter may have been skipped to */
}

static void qs_toggle(bool open)
{
    if (ui.qs_open == open)
        return;
    scene_capture();
    ui.qs_open = open;
    if (open)
    {
        ui.qs_sel = ui.qs_page = 0;
        seek_cancel();      /* the wheel is the cells' now */
    }
    go(open ? TK_QS_OPEN : TK_QS_CLOSE, open ? "qs open" : "qs close");
}

/* from Light and Sleep to Audio Effects, and back with MENU to the cell
   that opened it: the band grows or shrinks to its page */
void qs_page_go(int page)
{
    scene_capture();
    ui.qs_page = page;
    ui.qs_sel = page ? 0 : qs_cells() - 1;
    go(TK_QS_OPEN, page ? "qs effects" : "qs back");
}

/* the quick screen's Equalizer: the view Sound's opens, over whatever was
   under the quick screen; it comes back to the quick screen as it closes */
void qs_eq(void)
{
    if (ui.view == V_EQ)
    {
        qs_toggle(false);       /* the view is under it already */
        return;
    }
    scene_capture();
    /* Up next draws over any view: off while it shows */
    bool np = ui.np_open, q = ui.q_open, home = ui.home_on;
    int view = ui.view;
    ui.qs_open = ui.np_open = ui.q_open = ui.home_on = false;
    eq_enter_from_qs(np, q, home, view);
    /* Up next and the quick screen cannot fade: the view pushes the
       whole screen out to the left, edge to edge, as Track Info does */
    ui.view_push = true;
}

/* an effect being set: heard at once */
static bool effects_shown(void)
{
    if (ui.view == V_EQ || (ui.qs_open && ui.qs_page))
        return true;
    const struct column *c = &cols[depth];
    return !ui.np_open && !ui.home_on && !ui.view && c->kind == K_PANEL && c->ps == &pst[1]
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
    ui.section = e;
    ui.home_on = false;
    depth = 0;
    header_for(0);
    go(TK_HOME_OPEN, "home open");
}

static void home_back(void)
{
    scene_capture();
    ui.home_on = true;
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


static void seek_start(void)
{
    struct mp3entry *id3 = playing_id3();
    if (!id3 || !id3->length)
        return;
    ui.seek_on = true;
    ui.seek_ms = id3->elapsed;
    ui.seek_t0 = NOW_US();
    session_mark("seek");
}

static void seek_by(long ms)
{
    struct mp3entry *id3 = playing_id3();
    if (!id3)
    {
        ui.seek_on = false;
        return;
    }
    ui.seek_ms = MAX(0, MIN(ui.seek_ms + ms, (long)id3->length - 1));
    ui.seek_t0 = NOW_US();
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
    int w = ui.seek_on ? rb->wheel_status() : -1;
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
            const struct item *fc = file_chapter(id3, ui.seek_ms);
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
    if (!ui.seek_on || !ui.seek_hold)
        return;
    unsigned long now = NOW_US();
    struct mp3entry *id3 = playing_id3();
    const struct item *fc = file_chapter(id3, ui.seek_ms);
    long span = fc ? fc->len : id3 ? (long)id3->length : 0;
    int ramp = (int)(MIN(now - ui.seek_wind_t0, T_WIND_RAMP) / (T_WIND_RAMP / 256));
    long rate = MAX(8000L, span / 40);              /* ms a second */
    rate += 3 * (rate / 256) * ramp;
    long dt = (long)MIN((now - ui.seek_wind_at) / 1000, 100ul);    /* ms, a stall's capped */
    long ms = rate * dt / 1000;
    if (ms)
    {
        seek_by(ui.seek_hold * ms);
        ui.seek_wind_at = now;
    }
}

static void seek_apply(void)
{
    if (ui.seek_on && playing_id3())
    {
        rb->audio_pre_ff_rewind();
        rb->audio_ff_rewind(ui.seek_ms);
    }
    ui.seek_on = false;
    ui.seek_hold = 0;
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
    if (ui.q_open)
        queue_play();
    else if (ui.np_quick)
    {
        if (ui.np_chip < np_nchips())      /* the track may have changed */
            np_chip_at(ui.np_chip)->act(np_chip_at(ui.np_chip)->arg);
        else
            ui.np_chip = np_nchips() - 1;
    }
    else if (ui.seek_on)
        seek_apply();
    else
        seek_start();
}

/* ---------- per-frame update ---------- */
bool col_moving(const struct column *c)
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

    if (ui.tk_on)
    {
        if ((int)((now - ui.tk_t0) / 1000) >= tk_total[ui.tkind])
        {
            ui.tk_on = false;
            ui.art_fly = false;    /* the row draws its own thumbnail again */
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
    if (ui.seek_on && !ui.seek_hold && now - ui.seek_t0 > T_SEEK_IDLE * 1000ul)
        seek_apply();

    int k = clampi(dt * 256 / (SCROLL_TAU + dt), 1, 256);
    for (int i = 0; i <= depth; i++)
        anim |= col_step(&cols[i], k);
    if (ui.home_on)
        anim |= col_step(&hcol, k);
    if (ui.q_open)
        anim |= col_step(&qcol, k);
    if (qm_p != (ui.qm_open ? 256 : 0))
    {
        int t = clampi((int)((now - qm_t0) / 1000) * 256 / T_LEVEL, 0, 256);
        qm_p = lerp(qm_from, ui.qm_open ? 256 : 0, t);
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
    bool np = ui.np_open;

    if (kb_swallow(base, rel, rep))
        return;
    if (ui.view == V_KB && kb_handle(b))
        return;
    if (lift.c && lift.c != &qcol && pl_move_handle(b))
        return;
    if (ui.view == V_CLOCK && !np && !ui.qs_open && clk_handle(b))
        return;
    if (ui.view == V_STORAGE && !np && !ui.qs_open && stor_handle(b))
        return;
    if (ui.view == V_EQ && !np && !ui.qs_open && eq_handle(b))
        return;
    /* over Up next, the info keeps the keys but the quick screen's */
    if (ui.view == V_INFO && !ui.qs_open
        && (info_handle(b)
            || (np && (b & ~(BUTTON_REPEAT | BUTTON_REL)) != BUTTON_MENU)))
        return;
    if (ui.view == V_LEGAL && !np && !ui.qs_open && legal_handle(b))
        return;
    if (base == BUTTON_SCROLL_FWD || base == BUTTON_SCROLL_BACK)
    {
        if (rel)
            return;
        int dir = base == BUTTON_SCROLL_FWD ? 1 : -1;
        int fast = wheel_notches();
        if (ui.qs_open)
        {
            const struct qs_btn *qb = qs_btn_at(MIN(ui.qs_sel, qs_cells() - 1));
            if (qb->step)
                qb->step(qb->arg, dir * fast);
        }
        else if (np && ui.q_open && lift.c == &qcol)
            lift_step(dir);
        else if (np && ui.q_open && ui.rate_edit)
        {
            int v = clampi(rate_v + dir, 0, 10);
            if (v != rate_v)
                tick();
            rate_v = v;
        }
        else if (np && ui.q_open && ui.qm_open)
            move_sel(&qmcol, dir);
        else if (np && ui.q_open)
            move_sel(&qcol, dir);
        else if (np && ui.np_quick)
        {
            /* the wheel sets the value, as on the quick screens */
            const struct qs_btn *qb = np_chip_at(MIN(ui.np_chip, np_nchips() - 1));
            if (qb->step)
                qb->step(qb->arg, dir * fast);
        }
        else if (np && ui.seek_on)
        {
#ifdef HAVE_WHEEL_POSITION
            if (rb->wheel_status() >= 0)
                return;     /* seek_wheel follows the turn itself */
#endif
            /* a hundredth of the track, or of the chapter of a file, a
               notch; turned fast, up to a tenth an event */
            struct mp3entry *id3 = playing_id3();
            const struct item *fc = file_chapter(id3, ui.seek_ms);
            long span = fc ? fc->len : id3 ? (long)id3->length : 0;
            long step = MAX(1000L, span / 100);
            seek_by(dir * MIN(step * fast, MAX(step, span / 10)));
        }
        else if (np)
            np_volume(dir);
        else if (ui.home_on)
            move_sel(&hcol, dir);
        else if (ui.editing)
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
                qs_toggle(!ui.qs_open);
                break;
            }
            if (!rel)
                break;
            if (menu_long)
                menu_long = false;
            else if (ui.qs_open && ui.qs_page) qs_page_go(0);
            else if (ui.qs_open) qs_toggle(false);
            else if (np)
            {
                if (ui.q_open && lift.c == &qcol) q_drop(false);
                else if (ui.q_open && ui.rate_edit) ui.rate_edit = false;
                else if (ui.q_open && ui.qm_open) qm_show(false);
                else if (ui.q_open) queue_show(false);
                else if (ui.np_quick) ui.np_quick = false;
                else if (ui.seek_on) ui.seek_on = false;      /* cancel: playback never moved */
                else np_toggle(false);
            }
            else if (ui.editing) panel_select();
            else if (ui.home_on) np_resume_open();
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
            if (ui.qs_open)
            {
                /* the wheel sets a value, PREV/NEXT move the focus: the
                   click acts. Audio Effects opens its page, the Equalizer
                   its view, Sleep and a setting step to their next value;
                   Light only follows the wheel */
                if (!rel)
                    break;
                ui.qs_sel = MIN(ui.qs_sel, qs_cells() - 1);   /* playback may have stopped */
                const struct qs_btn *qb = qs_btn_at(ui.qs_sel);
                if (qb->act)
                    qb->act(qb->arg);
                break;
            }
            if (np && ui.q_open && (ui.qm_open || lift.c == &qcol))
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
                    if (ui.q_open)
                        qm_open_for(qcol.sel);
                    else
                    {
                        seek_cancel();
                        ui.np_quick = !ui.np_quick;
                        ui.np_chip = 0;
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
            if (!ui.home_on && menu_on(cols[depth].kind))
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
            if (ui.home_on)
                home_select();
            else if (cols[depth].kind == K_PANEL)
                panel_select();
            else if (cols[depth].kind == K_MENU)
                menu_act();
            else
                enter();
            if (ui.np_open)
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
                else if (playing_id3()) queue_show(!ui.q_open);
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
            if (ui.qs_open)
            {
                if (rel)    /* round the cells, the last one next to the first */
                    ui.qs_sel = (ui.qs_sel + (base == BUTTON_RIGHT ? 1 : qs_cells() - 1))
                             % qs_cells();
                break;
            }
            if (np && !ui.q_open && ui.np_quick)
            {
                if (rel)
                    ui.np_chip = (ui.np_chip + (base == BUTTON_RIGHT ? 1 : np_nchips() - 1))
                              % np_nchips();
                break;
            }
            /* tap: previous / next track; hold: wind, jumping on release */
            int dir = base == BUTTON_RIGHT ? 1 : -1;
            if (!np || ui.q_open || !playing_id3())
                break;
            if (rep)
            {
                if (!ui.seek_hold)
                {
                    seek_start();
                    if (!ui.seek_on)
                        break;
                    ui.seek_hold = dir;
                    ui.seek_wind_t0 = ui.seek_wind_at = NOW_US();
                }
                /* seek_wind moves it, every frame */
            }
            else if (rel)
            {
                if (ui.seek_hold)
                    seek_apply();
                else
                {
                    ui.seek_on = false;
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

/* a phase opened; false when the database will not take a search */
static bool sw_begin(int phase)
{
    sw.phase = phase;
    sw.disk = fw_cold(phase == SW_POD ? FW_EP : FW_BOOK);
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
    if (home_db_ready || !ui.home_on || !TIME_AFTER(*rb->current_tick, due))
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
    bool moved = (ui.home_on || cols[depth].kind == K_PANEL)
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
    fw_forget();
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
    if (!ui.home_on && ui.section == H_PODCASTS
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
    if (ui.q_open && q_book)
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
    if (!ui.home_on && ui.section == H_BOOKS
        && (cols[depth].kind == K_BOOKS || cols[depth].kind == K_CHAPTERS))
        book_reload();
}

/* a panel's walk owed or under way: it waits for a quiet disk */
bool sw_busy(void)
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
        if (fw_cold(run == OWE_POD ? FW_EP : FW_BOOK) && (ram_coming() || !disk_up()))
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
        if (ui.home_on)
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
    np_setup();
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
    ui.np_open = ui.q_open = ui.qs_open = ui.editing = false;
    lift.c = NULL;
    qm_reset();
    edit_p = 0;
    tw_set(&tw_edit, 0);
    reset_column(&cols[0], 0);
    reset_column(&hcol, 0);
    home_scan();
    ui.home_on = true;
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
    toast_clear();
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
    if (ui.home_on || c->kind != K_PANEL || c->ps->src != battery_rows)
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
    if (ui.home_on || now - db_seen_us < 100000)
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
        section_list(&cols[0], ui.section);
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
        bool anim = ui.tk_on || vol_shown || edit_p != (ui.editing ? 256 : 0) || clk_moving()
                    || light_easing()
                    || stor_busy() || eq_moving() || ui.seek_on || mk.at
                    || (ui.q_open && col_moving(&qcol)) || qm_p != (ui.qm_open ? 256 : 0)
                    || (qm_p && col_moving(&qmcol)) || art_fading()
                    || toast_moving(NOW_US());
        for (int i = 0; i <= depth; i++)
            anim |= col_moving(&cols[i]);
        if (ui.home_on)
            anim |= col_moving(&hcol);
        anim |= hg_step(ui.home_on && !ui.tk_on && hcol.count
                        && home_ent[hcol.sel] == H_MUSIC
                        && rb->is_backlight_on(true), &dirty);
        boost(&ui_up, anim);
        if (!anim)
            session_end();      /* idle: the next movement is a new animation */
        /* while the art loader works, look for what it brings in often */
        long tmo = art_idle ? HZ / 2 : HZ / 25;
        if (ui.np_open && !ui.tk_on)
            tmo = MIN(tmo, HZ / 4);     /* the elapsed time redraws at 4 Hz */
        if (kb_following())
            tmo = 1;            /* the thumb on the wheel: follow it closely */
        if (plf.on)
            tmo = 1;            /* a playlist's tracks being named */
        if (hg_showing())
            tmo = MIN(tmo, HZ / 25);    /* the drift: subpixel edges at 25 Hz */
        if (sw.phase || scans_owed)
            tmo = MIN(tmo, HZ / 25);    /* the panels' walk under way */
        if (!anim)              /* up again when it starts fading out */
            tmo = toast_tmo(tmo, NOW_US());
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
        wd_pass_begin();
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
        dirty |= stor_walk(8000);       /* true when the walk ended */
        dirty |= plf_step(8000);
        dirty |= upd_later_taken();
        makeup_step(false);
        low_latency(effects_shown());
#ifdef HAVE_WHEEL_POSITION
        seek_wheel();
        dirty |= kb_wheel();
#endif
        seek_wind();
        dirty |= light_step(NOW_US());
        bool kb_held = kb_step();
        if (!anim && !ui.tk_on)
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
            ui.art_hold = false;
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
            ui.art_hold = false;
            art_poke();         /* the hero's decode waited on the start */
        }
        dirty |= wait_shown;    /* a wait left over the frame goes */
        wait_shown = false;

        unsigned long t_up = NOW_US();
        now_us = t_up;
        /* the screen moving holds the decodes back, a cover fading in does not */
        bool moving = update(t_up);
        if (moving || ui.tk_on)
            ui_move_us = t_up;
        anim = moving || hg_moving()
               || art_fading() || toast_moving(t_up) || clk_moving() || eq_moving()
               || ui.seek_on       /* the playhead follows the wheel or a held key */
               || kb_held       /* a held button fills its mark */
               || light_easing() /* brightness glides between frames too */
               || stor_fading(t_up);
        if (art_arrival != art_seen)
        {
            art_seen = art_arrival;
            /* a fade of its own, not the tail of what the user started */
            if (!session_on() && !rb->strcmp(pending_what, "idle"))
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
        if (ui.np_open && !ui.tk_on && t_up - np_drawn >= 250000)
            dirty = true;       /* elapsed time moves */
        if (addt.stale)
        {
            addt.stale = false;
            dirty = true;       /* Add Tracks: a row's count still to read */
        }
        /* the scrolling text steps on its own, but not under a toast */
        scr_ms = scr_next(t_up);
        if (scr_ms == 0 && toast_up())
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
            lcd_cpu_roll();
#endif
            seg_prev.draw = t1 - t0;
            seg_prev.lcd = t2 - t1;
            art_prev = us_art;
            dec_prev = art_decoding;
            dirty = false;
            if (ui.np_open && !ui.tk_on)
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
        if (!ui.tk_on && launch.phase == LP_ASKED)
        {
            launch_run();
            dirty = true;
        }
        if (!ui.tk_on && resume_pending)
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
            if (ui.home_on && !ui.np_open)
                home_refresh();     /* Resume is Now Playing now */
        }
        /* a long PLAY with nothing loaded: Now Playing opened empty; the
           resume's track and cover are read once the slide is over */
        if (!ui.tk_on && resume_scan)
        {
            resume_scan = false;
            if (!playing_id3() && !resume_pending)
                resume_find();
        }
        t_end = NOW_US();
        seg_prev.after = t2 ? t_end - t2 : 0;
        if (t_end - t_in > WD_US)
            wd_note(t_end - t_in, t_hd - t_in, wd_b, ui.view, ui.np_open, ui.tk_on);
    }
    session_end();
    boost(&ui_up, false);
    low_latency(false);
    makeup_step(true);
    live = false;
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
    if (!shell_up)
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
    if (!shell_up && boot_up)
    {
        char b[160];
        rb->vsnprintf(b, sizeof(b), fmt, ap);
        boot_status(b, -1);
        if (ticks)
            rb->sleep(ticks);
        return true;
    }
    if (!shell_up)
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
    if (!shell_up && !boot_up)
        return false;
    char buf[160];
    rb->vsnprintf(buf, sizeof(buf), fmt, ap);
    if (!shell_up)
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
    if (!shell_up)
    {
        setup();
        show();
        open_home();
        shell_up = true;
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
