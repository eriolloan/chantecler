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

/* The kernel, and what the interface's files share. shell.c holds the
   main loop (run), the columns and their arenas, the launch, the
   settings panels and the watchers; this header is what the interface's
   own files tell each other: the data model (item, column, arena), the
   screen's state (struct shell_ui) and the layout every screen shares.
   Not the core contract (that is shell.h), and not the drawing kit (that
   is widgets.h). */

#ifndef _SHELL_INTERNAL_H_
#define _SHELL_INTERNAL_H_

#include "plugin.h"
#include "shell/widgets.h"     /* the layout below reads the theme's metrics */

/* a microsecond count as ms with one decimal, for the logs */
#define MS(us) (us) / 1000, (us) / 100 % 10

/* ---------- the layout every screen shares ---------- */
#define HOME_X      24      /* layout.home.x */
#define TITLE_Y     20
#define HDR_Y       (met->hdr_y)

/* a segmented control's box sliding from one half to the other: the
   clock's 24h / AM-PM and the restart prompt's buttons */
#define T_CLK_STEP  140

/* ---------- how long a transition's parts take ---------- */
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

/* ---------- transitions ---------- */
/* what is playing out; tk_total, in shell.c, holds each one's length */
enum tk { TK_NONE, TK_IN, TK_OUT, TK_NP_OPEN, TK_NP_CLOSE, TK_PLAY,
          TK_QUEUE_OPEN, TK_QUEUE_CLOSE, TK_QS_OPEN, TK_QS_CLOSE,
          TK_UNPLAY, TK_HOME_OPEN, TK_HOME_BACK, TK_VIEW_OPEN, TK_VIEW_CLOSE,
          TK_ADDT_OPEN, TK_ADDT_CLOSE };
/* start one, and name it for the frame log */
extern const char *const home_names[];      /* home's entries, by section */


void go(int kind, const char *what);
/* keep what is on screen as the transition's starting point; a screen
   calls it before it opens or closes */
void scene_capture(void);
void seek_cancel(void);     /* the wheel stops moving a target */
void book_start(int k, bool anim);  /* play chapter k of the live book */

/* MENU is held: the quick screen owns it, so a screen declines its own
   MENU when this is set. Owned by handle(), in shell.c. */
extern bool menu_long;

/* kib in MB under a GB, then in GB, one decimal under 100 */
void fmt_size(char *buf, size_t n, unsigned long kib);

/* ---------- the data model ---------- */
/* A column is a level of the browser: its rows, its selection, the
   filters that loaded it. shell.c owns the four levels and the context
   menu over them; every screen that reads a row takes one of these. */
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
#define PROWS_MAX 16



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

/* a panel's rows, those shown, and their settings; a category's panel
   and Audio Effects, over it, each have theirs */
struct pstate {
    const struct prow *src;
    int nsrc;
    struct prow rows[PROWS_MAX];
    const struct settings_list *set[PROWS_MAX];
    struct item items[PROWS_MAX];
};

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
/* Add Tracks: the picker over a playlist, and what it has checked */
struct addtrk {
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
};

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

/* an episode or a chapter: never played, under way with a resume
   position, or heard to the end */
enum { EP_NEW, EP_PROG, EP_DONE };

/* ---------- the database, as the interface reads it ---------- */
/* UI thread only: the loaders and the screens share these, one at a
   time, and never touch them from the covers' thread */
/* one tag of the entry the search stands on; "<Untagged>" counts as none */
bool entry_tag(struct tagcache_search *tcs, int tag, char *buf, long n);
/* narrow a search to what loaded the column */
/* room in an arena: n items from its start, a string from its end;
   NULL when it is full */
void *arena_items(struct arena *a, size_t n);
const char *arena_str(struct arena *a, const char *s);
int pq_gap(const struct column *c, int k);   /* the gap a lifted row leaves */
int row_h(const struct column *c, int k);    /* a row's height, gap included */

/* a panel row's label, and how it behaves */
const char *prow_label(const struct prow *p);
bool set_is(const struct settings_list *s, uint32_t f);
bool row_slides(const struct prow *p, const struct settings_list *s);
bool panel_slider(const struct column *c, int k);
bool row_is_header(const struct column *c, int k);
bool row_tall(const struct column *c, int k);   /* two lines high */
extern int edit_p;      /* 0..256, a row opening while its slider has the wheel */
extern int rate_v;      /* 0..10, half stars, while a rating is set */

/* Add Tracks: what a row's tracks have checked, counted and kept */
struct acnt *at_cnt(uint32_t id);
uint32_t at_cid(const struct column *c, int k);
void review_fill(struct column *c, int k);
int at_find(const char *file);          /* the slot a checked path has, -1 none */
bool rc_prev(const struct column *c, int k);    /* the row is the way back */
extern struct addtrk addt;
extern struct column qmcol;     /* Up next's menu */

int row_cover(const struct column *c, int k);   /* its thumbnail's size, 0 none */
int row_open(const struct column *c, int k);    /* how far it is open, 0..256 */
int row_sel_k(const struct column *c, int k);   /* its selected height */
bool col_moving(const struct column *c);        /* its scroll has not settled */
extern bool vol_shown;      /* the volume overlay is up */
int vol_vis(void);          /* how far it shows, 0..256 */

/* the track the sheet shows: the playing one, or the resume track */
struct mp3entry *shown_id3(void);
extern bool resume_ok;              /* the resume track was read */
extern char resume_path[MAX_PATH];
extern struct mp3entry resume_id3;  /* its tags, valid with resume_ok */
extern bool pend_on;                /* a press is waiting to sound */
extern struct mp3entry pend_id3;    /* its tags, until the core has them */
extern uint32_t pend_key, pend_show;    /* its cover's keys */
extern uint32_t resume_key, resume_show;
extern int home_ent[];              /* home row -> entry */
extern struct item home_items[];    /* home's rows */
#define ROOT_N 4        /* Artist, Album, Genre, Recent */
extern struct item root_items[ROOT_N];  /* the browser's first level */
extern const char *soon_ctx, *soon_count;   /* what an empty page says */
extern bool soon_db;        /* the list waits on the database */

/* the pod/book panels walk every filename in the database: owed walks
   go a slice per pass (sw_step) */
#define OWE_POD  1u
#define OWE_BOOK 2u
extern unsigned scans_owed;

/* level 1's more: a playlist's tracks, Add Tracks' picks with them */
#define PLTRACKS_MEM (1u << 20)

/* the settings categories, each a panel of rows */
struct pcat { int lang; const struct prow *rows; int n; };
#define NPCATS_ 3       /* Sound, Display, General */
extern const struct pcat pcats[NPCATS_];
#define NPCATS NPCATS_
extern struct item pcat_items[NPCATS_];
extern struct pstate pst[2];
extern struct tween tw_edit;
#define BATTERY_ROWS_N 2
extern const struct prow battery_rows[BATTERY_ROWS_N];
extern bool big_batt;       /* Battery's switch: a capacity of its own */

extern struct item menu_items[];    /* the browser's menu */
extern struct item qm_items[];      /* Up next's */
extern int qm_from, qm_ep;
extern unsigned long qm_t0;
extern bool qm_ep_done;
extern bool play_long, sel_long, ep_press;
extern bool quit, usb_back;
extern bool charge_go;
extern long charge_toast_at;
extern bool resume_pending, resume_scan;

void ep_spot(int idx, long *el, long *off);
void hdr_all(void);
void load_keep(struct column *c);
enum { LA_NONE, LA_LIST, LA_PLFILE, LA_BOOK };   /* what a launch plays */
void launch_ask(int kind, const struct column *c, bool one,
                const struct item *it, int idx, long el, long off);
void launch_cancel(void);
void book_resume(void);
void cancel_shutdown(void);
extern char pod_art_path[MAX_PATH]; /* an episode of the show listed */
const char *leaf_name(const char *path);

extern int qm_p;        /* 0..256, how far Up next's menu is open, linear */
extern int qm_k;        /* the Up next row it is for */

/* the core's setting a panel row is bound to, NULL for the rest */
const struct settings_list *prow_setting(const struct prow *p);
#define FX_ROWS_N 5
extern const struct prow fx_rows[FX_ROWS_N];    /* Audio Effects' rows */
void setting_step(const struct settings_list *s, int dir, int notches);

void pcat_names(void);      /* the settings categories' labels, from the core */

void qs_eq(void);           /* the quick screen hands over to the EQ */
void qs_page_go(int page);  /* its first page, or Audio Effects */


/* the raw genre strings of a loaded column collapse into single genres */
void genres_merge(struct column *c);

/* the orders a loaded column sorts in */
int cmp_name(const void *a, const void *b);
int cmp_track(const void *a, const void *b);
int cmp_genre_track(const void *a, const void *b);

void add_filters(struct tagcache_search *tcs, const struct column *c);
/* the filters that would load row k of c, into n */
void cat_filters(const struct column *c, int k, struct column *n);
/* database paths carry a volume specifier (/<HDD0>/...), playback paths
   don't */
const char *db_rel(const char *path);
/* how long a book or a chapter lasts, has left, or that it was heard */
void left_str(char *buf, size_t n, int state, long ms, bool book);
/* the book whose chapters are listed */
extern struct column bcol;

/* the keyclick, when the hardware has one and the setting asks */
void tick(void);

/* the wheel's own acceleration: notches this event is worth, more the
   faster it turns; 1 turned slowly */
int wheel_notches(void);

#define SB_H        16      /* statusbar.height */

/* a list row's height, and the extra left margin its label takes in
   focus: every list screen is laid out on these */
#define ROW_H       (met->row_h)
#define ROW_SEL_H   (met->row_sel_h)
#define SEL_INDENT  8       /* extra left margin of the selected label */

struct podpanel {
    bool any, in_prog;
    char show[52], ep[64], path[MAX_PATH];
    uint32_t key;
    int left_min, unread;
};
extern struct podpanel pod;

/* the book heard last, for home's panel; left_other: what is left of its
   files but the one playing, which counts down live */
struct bookpanel {
    bool heard;
    int count;
    char title[52], path[MAX_PATH];
    uint32_t key;
    long left_other, left_file;
};
extern struct bookpanel bk;

/* how deep the scene of columns goes */
#define MAX_LEVELS 5

/* home's menu, as a column of its own */
extern struct column hcol;
/* a row's selection, and whether a column is Podcasts' In Progress */
int row_sel(const struct column *c);
bool ip_list(const struct column *c);

/* the title at level d: what comes before the name, and the name */
void title_of(int d, const char **pre, const char **name);

/* a level opened, a column emptied for it, its header read */
void start_level(int to, const char *what);
void reset_column(struct column *n, int level);
void header_for(int d);
/* a column's selection placed at s, its row opened */
void col_place(struct column *c, int s);
/* the file of the playlist a row stands for */
void pl_path(const struct item *it, char *buf, size_t n);

/* a column's rows read, by its kind; where its selection sits */
bool load_column(struct column *c);
/* the database's RAM copy is out, under a commit: a search opened now
   reads the indexes off the disk against the indexer's own reads */
bool db_blocked(void);
void select_row(struct column *c, int s);

/* Up next's menu closed */
void qm_reset(void);

/* a row lifted, in Up next, the playlists or a playlist's tracks: the
   wheel moves it among its list's rows from floor on, until dropped */
struct liftrow {
    struct column *c;       /* its list; NULL: none lifted */
    int from, floor;
    void (*fill)(struct column *c, int k);  /* a row read before it moves */
};
extern struct liftrow lift;

/* the playlists the catalog holds, and the capture held for Recent */
extern int n_playlists;
extern bool cap_held;

/* the levels' arenas */
extern struct arena arenas[MAX_LEVELS];

/* Add Tracks: the picker is up */
bool addt_on(void);

/* the columns on screen, and the level the active one is at */
extern struct column cols[MAX_LEVELS];
extern int depth;
/* a column is being loaded: no art prefetch */
extern bool cols_busy;

/* what a row shows, and what it is: the loader keys covers off these */
bool thumbs_in(const struct column *c);
bool ip_row(const struct column *c, int k);
bool is_episode(const char *path);
bool is_book_file(const char *path);
bool loose_file(const char *path);
uint32_t ep_key(const char *path);
/* the playing track's cover key, and its show's where it has one */
void track_cover(const struct mp3entry *id3, uint32_t *key, uint32_t *show);

/* the loader's jobs that belong to the shell: the queue being made under
   a launch, and the sweep of what Now Playing holds */
bool launch_job(void);
bool sw_busy(void);

/* the journal's paragraphs whose counters stay in shell.c, printed from
   art_log where they have always been */
void loads_log(int fd);
void sound_log(int fd);

/* the interface owns the screen: false before it is up and once it has
   handed it back, when a full-screen state draws for the core instead.
   Owned by show() / hide(), in shell.c. */
extern bool shell_up;

/* the CPU idles at a quarter of its speed: each thread holds its own
   boost, *up its state */
void boost(bool *up, bool on);

/* the status bar across the top, w px wide */
void draw_statusbar(int w);

/* a message over the screen: kind TK_*, icon TI_*, the detail line NULL
   for none */
void toast_show(int kind, int icon, const char *title, const char *detail);

/* the analog volume makes up for the DSP's cuts ahead of its boosts:
   cb tenth dB, down at once, up once the audio already buffered played */
void makeup_to(int cb);

/* the track the core plays, NULL when nothing does */
struct mp3entry *playing_id3(void);

/* ---------- the screens ---------- */
/* what the browser shows; also home's rows, in this order */
enum { H_NP, H_MUSIC, H_PODCASTS, H_BOOKS, H_PLAYLISTS, H_SETTINGS, H_COUNT };
/* a screen of its own in place of the browser (the scene's ND_VIEW):
   Time & Date, Storage, Equalizer, Track Info, Legal Notices */
enum { V_NONE, V_CLOCK, V_STORAGE, V_EQ, V_INFO, V_KB, V_LEGAL };

/* screens and overlays; input precedence, highest first: keyboard >
   lifted row > full views (clock, storage, EQ, info, legal; Track Info
   keeps its keys over Now Playing, all but MENU) > quick screen > Now
   Playing (queue > chips > seek > volume) > home > a panel slider
   (editing) > the browser's list. handle() offers each button down this
   order; a handler may decline and let it fall through. Owned by the
   main loop; the covers' thread never writes it. */
struct shell_ui {
    bool home_on;       /* home is the screen, target state */
    int section;        /* what the browser shows (H_*) */
    int view;           /* full screen replacing the browser (V_*) */
    /* the view last opened is a page that pushes the screen out, not a
       panel over it: Track Info's; its close plays the same way */
    bool view_push;
    bool np_open;       /* Now Playing, target state */
    bool np_quick;      /* the chips take the wheel */
    int np_chip;
    bool q_open;        /* Up next, over Now Playing */
    bool qm_open;       /* Up next's menu, target state */
    bool qs_open;       /* the quick screen, a band over everything */
    int qs_page;
    int qs_sel;         /* the cell in focus, in reading order */
    /* lookup: the wheel, or a held PREV / NEXT, moves a target position */
    bool seek_on;
    int seek_hold;      /* -1 / 1 while PREV / NEXT is held */
    unsigned long seek_wind_t0, seek_wind_at;   /* held since, last moved */
    long seek_ms;
    unsigned long seek_t0;
    bool editing;       /* a panel slider holds the wheel */
    bool rate_edit;     /* the wheel sets the playing track's rating */
    bool tk_on;         /* a transition is running */
    int tkind;          /* enum tk, shell.c */
    unsigned long tk_t0;
    int cur_py;         /* the NP sheet's top edge, this frame */
    bool art_rides;     /* the cover leaves with the sheet, not alone */
    /* the flight's browser end is the selected row's thumbnail, not a
       cover of the level's own: on while the flight lasts */
    bool art_fly;
    /* decodes held until the pressed track sounds: the first buffering
       has the drive to itself. True exactly while a sound is being
       measured (snd_req != 0), set and cleared at its four sites. */
    bool art_hold;
};
extern struct shell_ui ui;

#endif /* _SHELL_INTERNAL_H_ */
