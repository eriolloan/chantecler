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
#include "shell/home.h"
#include "shell/input.h"
#include "shell/queue.h"
#include "shell/npdraw.h"
#include "shell/rows.h"
#include "shell/scene.h"
#include "shell/shows.h"
#include "shell/keyboard.h"
#include "shell/langs.h"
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
unsigned scans_owed;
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
/* [SND_SILENCE] from silence, [SND_OVER] over a playing track: the core
   empties a 49 MB buffer before it refills, so one start is dearer than
   the other by construction. A single ceiling over both says nothing */
unsigned long snd_max_ms[2];
static unsigned long launch_last_ms;
unsigned long launch_max_ms[2];     /* the queue made and started */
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
                     "last %lu ms, max %lu ms from silence, %lu ms over a track\n",
                     snd_n, snd_last_ms, snd_max_ms[SND_SILENCE], snd_max_ms[SND_OVER]);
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
    if (launch_max_ms[SND_SILENCE] || launch_max_ms[SND_OVER])
        rb->fdprintf(fd, "launch: the queue made and its track started under the opening: "
                     "last %lu ms, max %lu ms from silence, %lu ms over a track\n",
                     launch_last_ms, launch_max_ms[SND_SILENCE], launch_max_ms[SND_OVER]);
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

struct item root_items[ROOT_N] = {
    { .name = "Artist" }, { .name = "Album" }, { .name = "Genre" }, { .name = "Recent" },
};
static const char *const root_ctx[] = { "by artist", "by album", "by genre",
                                        "recently played" };

/* ---------- context menus ---------- */
#define MENU_SEP_H  9
struct item menu_items[MENU_MAX];    /* the browser's menu */
struct item qm_items[MENU_MAX];      /* Up next's */
struct column qmcol;
int qm_p;            /* 0..256, how far it is open, linear */
int qm_from;
unsigned long qm_t0;
int qm_k;            /* the Up next row it is for */
int qm_ep = -1;      /* its episode's database entry, -1 none */

/* Up next's menu, a row lifted, a rating being set: all let go */
void qm_reset(void)
{
    ui.qm_open = ui.rate_edit = false;
    if (lift.c == &qcol)
        lift.c = NULL;
    qm_p = 0;
}

bool qm_ep_done;     /* that episode counts as played */
struct liftrow lift;
int rate_v;          /* 0..10, half stars */

/* ---------- home ---------- */
const char *const home_names[H_COUNT] = {
    "Now Playing", "Music", "Podcasts", "Audiobooks", "Playlists", "Settings",
};
struct column hcol;              /* the home menu */
struct item home_items[H_COUNT];
int home_ent[H_COUNT];           /* row -> entry: Now Playing drops out
                                           when nothing plays nor can resume */
bool resume_ok;
bool resume_pending, resume_scan;
char resume_path[MAX_PATH];
uint32_t resume_key, resume_show;
struct mp3entry resume_id3;     /* its tags, valid with resume_ok */
static int lib_albums, lib_artists, lib_tracks;
int n_playlists;
struct podpanel pod;
struct bookpanel bk;
char pod_art_path[MAX_PATH];     /* an episode of the show listed */
const char *soon_ctx, *soon_count;   /* what an empty page says */
bool soon_db;    /* Podcasts' or Audiobooks' list waits on the database */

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
const struct prow fx_rows[FX_ROWS_N] = {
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
const struct prow battery_rows[BATTERY_ROWS_N] = {
    { P_SETTING, -1, "Bigger Battery Installed", OFF_BIG_BATT, false },
    { P_SETTING, LANG_BATTERY_CAPACITY, "Capacity",
      offsetof(struct user_settings, battery_capacity), false },
};
bool big_batt;   /* the switch, read from the capacity on the way in */
#endif
/* the core's System screen, in its order: no rows, a core screen */
const struct pcat pcats[NPCATS_] = {
    { LANG_SOUND,       sound_rows,   ARRAYLEN(sound_rows) },
    { LANG_DISPLAY,     display_rows, ARRAYLEN(display_rows) },
    { LANG_GENERAL,     general_rows, ARRAYLEN(general_rows) },
};
struct item pcat_items[NPCATS];
/* the categories' names, the core's strings: read again when a language
   loads, the old ones gone with the old language */
void pcat_names(void)
{
    for (int i = 0; i < NPCATS; i++)
    {
        pcat_items[i].name = (const char *)rb->str(pcats[i].lang);
        pcat_items[i].fit_w = -1;
    }
}
struct pstate pst[2];
int edit_p;          /* 0..256, row opening while the slider has the wheel */
struct tween tw_edit;    /* edit_p, sampled once a frame */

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

void at_index(void)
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
bool at_add(const char *file)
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
void at_drop(int i)
{
    addt.e[i].file = NULL;
    addt.gen++;
}

void at_pack(void)
{
    int n = 0;
    for (int i = 0; i < addt.n; i++)
        if (addt.e[i].file)
            addt.e[n++] = addt.e[i];
    addt.n = n;
    at_index();
}

const char *at_file(int i) { return addt.e[i].file; }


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
bool load_review(struct column *c)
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
    struct plreader r;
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
void recent_sync(void)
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
bool pq_capture(struct pqinfo *q)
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

bool pq_write(const struct pqinfo *q)
{
    int fd = rb->open(PQ_INFO, O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd < 0)
        return false;
    bool ok = rb->write(fd, q, sizeof(*q)) == (ssize_t)sizeof(*q);
    rb->close(fd);
    return ok;
}

bool pq_read(struct pqinfo *q)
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
void ep_spot(int idx, long *el, long *off)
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

bool db_blocked(void)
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
    /* A playlist's rows are its file's lines, which the database has no
       say in: only their titles come from it, and they come a slice a
       frame. It shows its rows and asks to be read again when the copy
       is back, rather than stand empty for the commit. */
    if (db_blocked()
        && c->kind != K_SHOWS && c->kind != K_EPISODES && c->kind != K_BOOKS
        && c->kind != K_CHAPTERS && c->kind != K_PLAYLISTS
        && c->kind != K_PLTRACKS)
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
    if (c->kind == K_PLTRACKS && db_blocked())
    {
        c->stale = true;        /* its titles are owed, its rows are there */
        db_cols_wait = true;
        db_defers++;
    }
    return ok;
}

/* ---------- settings ---------- */
const char *prow_label(const struct prow *p)
{
    return p->text ? p->text : (const char *)rb->str(p->lang);
}

bool set_is(const struct settings_list *s, uint32_t f) { return (s->flags & f) == f; }
/* int and sound settings slide; bools switch; the rest show their value */
static bool set_slides(const struct settings_list *s)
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




/* MENU held belongs to the quick screen: a screen that sees it declines
   its own MENU. The other three are the browser's own long presses. */
bool menu_long;
bool play_long, sel_long, ep_press;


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
void hdr_all(void)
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
bool quit, usb_back;

/* the interface owns the screen: show() sets it, hide() clears it */
bool shell_up;
static bool live;           /* the loop has the screen; a toast over a core
                               screen holds the core's thread instead */
static bool wait_shown;     /* a wait drawn over the frame: the next one clears it */
bool charge_go;          /* turned off with power in: the charging screen */
long charge_toast_at;    /* tick: power came in, the toast if no host takes it */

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
void panel_open(struct column *n, const struct prow *src, int nsrc, struct pstate *ps)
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
void load_keep(struct column *c)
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

void np_toggle(bool open);

/* a launch a press asked for, run by the covers' thread while Now
   Playing opens over the list (launch_job): stopping what plays waits
   its fade out, 0.4 s, and making the queue writes the disk, behind its
   wake when it is down: 0.5 to 1.1 s of a press with nothing moving,
   measured on device, were it run in the press. Run once the opening
   was over, as it was first, the opening's 430-460 ms came before the
   first sound. */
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
struct mp3entry pend_id3;
uint32_t pend_key, pend_show;
bool pend_on;

struct mp3entry *shown_id3(void)
{
    return pend_on ? &pend_id3 : playing_id3();
}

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

void launch_cancel(void)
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
    unsigned long *lm = &launch_max_ms[snd_now.over ? SND_OVER : SND_SILENCE];
    *lm = MAX(*lm, launch_last_ms);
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
void launch_ask(int kind, const struct column *c, bool one, const struct item *it,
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
void book_resume(void)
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
                /* a playlist waited for its titles, not for its rows:
                   they stay, and the selection with them */
                if (cols[i].kind == K_PLTRACKS)
                {
                    cols[i].stale = false;
                    pl_name_late(&cols[i]);
                }
                else
                {
                    load_column(&cols[i]);
                    col_place(&cols[i], 0);
                }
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
    bool q_more = false;                /* Up next has rows still to read */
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
        if (plf.on || q_more)
            tmo = 1;            /* a playlist's tracks, Up next's, being named */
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
        int qs = queue_step(5000);
        dirty |= (qs & QS_NAMED) != 0;
        q_more = (qs & QS_MORE) != 0;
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
            unsigned long *sm = &snd_max_ms[snd_now.over ? SND_OVER : SND_SILENCE];
            if (snd_last_ms > *sm)
                *sm = snd_last_ms;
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
