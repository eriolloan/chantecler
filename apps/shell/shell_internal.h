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
   main loop (run), the columns and their arenas, their headers, Music's
   Recent and the watchers; this header is what the interface's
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


void go(int kind, const char *what);
/* keep what is on screen as the transition's starting point; a screen
   calls it before it opens or closes */
void scene_capture(void);
void seek_cancel(void);     /* the wheel stops moving a target */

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

struct pstate;          /* a settings panel's rows and settings: prefs.h */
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

bool row_is_header(const struct column *c, int k);
bool row_tall(const struct column *c, int k);   /* two lines high */
extern int rate_v;      /* 0..10, half stars, while a rating is set */

bool rc_prev(const struct column *c, int k);    /* the row is the way back */

int row_cover(const struct column *c, int k);   /* its thumbnail's size, 0 none */
int row_open(const struct column *c, int k);    /* how far it is open, 0..256 */
int row_sel_k(const struct column *c, int k);   /* its selected height */
bool col_moving(const struct column *c);        /* its scroll has not settled */
extern bool vol_shown;      /* the volume overlay is up */
int vol_vis(void);          /* how far it shows, 0..256 */

#define ROOT_N 4        /* Artist, Album, Genre, Recent */
extern struct item root_items[ROOT_N];  /* the browser's first level */
extern const char *soon_ctx, *soon_count;   /* what an empty page says */
extern bool soon_db;        /* the list waits on the database */
extern bool soon_ram;       /* on its copy in RAM alone */


/* level 1's more: a playlist's tracks, Add Tracks' picks with them */
#define PLTRACKS_MEM (1u << 20)


extern struct item menu_items[];    /* the browser's menu */
extern bool play_long, sel_long, ep_press;
extern bool quit, usb_back;
extern bool charge_go;
extern long charge_toast_at;

void ep_spot(int idx, long *el, long *off);
void hdr_all(void);
void load_keep(struct column *c);
void cancel_shutdown(void);
extern char pod_art_path[MAX_PATH]; /* an episode of the show listed */
const char *leaf_name(const char *path);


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

/* how deep the scene of columns goes */
#define MAX_LEVELS 5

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
/* a column's rows read, by its kind; where its selection sits */
bool load_column(struct column *c);
/* a new queue, as the core makes it (a playlist's file, or empty), the
   one it replaces kept for Recent when it played music; -1: failed */
int queue_new(const char *dir, const char *file);
/* the database's RAM copy is out, under a commit: a search opened now
   reads the indexes off the disk against the indexer's own reads */
bool db_blocked(void);
void select_row(struct column *c, int s);

/* a row lifted, in Up next, the playlists or a playlist's tracks: the
   wheel moves it among its list's rows from floor on, until dropped */
struct liftrow {
    struct column *c;       /* its list; NULL: none lifted */
    int from, floor;
};
extern struct liftrow lift;

/* the playlists the catalog holds, and the capture held for Recent */
extern int n_playlists;
extern bool cap_held;

/* the levels' arenas */
extern struct arena arenas[MAX_LEVELS];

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


/* the interface owns the screen: false before it is up and once it has
   handed it back, when a full-screen state draws for the core instead.
   Owned by show() / hide(), in shell.c. */
extern bool shell_up;

/* the database being built, as db_gen_watch() in shell.c follows it */
extern bool db_updating;            /* an update scan runs */
extern int db_checked;              /* its files so far */
extern int db_regens;               /* times a scan had the lists redone */
extern int db_gen_seen;             /* the changes the lists took in */
extern bool lib_asked;              /* Update Library was pressed */
extern int lib_scans;               /* the scan count then */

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
   Time & Date, Storage, Equalizer, Track Info, the keyboard, Legal
   Notices. Each has its line in views.c */
enum { V_NONE, V_CLOCK, V_STORAGE, V_EQ, V_INFO, V_KB, V_LEGAL };

/* screens and overlays; input precedence, highest first: a lifted row
   or the keyboard (each takes every button, never both up) > full views
   (clock, storage, EQ, info, legal; Track Info opened from Up next
   keeps its keys over Now Playing, all but MENU, PLAY, PREV and NEXT; views.h,
   VO_*) > quick screen > Now Playing (queue > chips > seek > volume) >
   home > a panel slider (editing) > the browser's list. handle() offers
   each button down this order; a handler may decline and let it fall
   through. Owned by the main loop; the covers' thread never writes it. */
struct shell_ui {
    bool home_on;       /* home is the screen, target state */
    int section;        /* what the browser shows (H_*) */
    int view;           /* full screen replacing the browser (V_*) */
    /* the view last opened is a page that pushes the screen out, not a
       panel over it: Track Info's; its close plays the same way */
    bool view_push;
    /* Track Info was opened from Up next: a screen over Now Playing.
       Opened from a list it is a view like the others, under the sheet
       when Now Playing opens over it. */
    bool info_np;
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
    /* what a held PREV / NEXT did to show the bar, and undoes as it is
       let go: Now Playing opened, Up next set aside, or Up next and
       what is up on it (its menu, a lifted row, a track's info) left
       out of the scene, untouched */
    enum { PEEK_NONE, PEEK_NP, PEEK_QUEUE, PEEK_UNDER } seek_peek;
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
       has the drive to itself. True exactly while a sound start is
       being timed (snd_armed()). */
    bool art_hold;
};
extern struct shell_ui ui;

#endif /* _SHELL_INTERNAL_H_ */
