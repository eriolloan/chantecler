/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2005 by Miika Pekkarinen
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
#ifdef HAVE_TAGCACHE
#ifndef _TAGCACHE_H
#define _TAGCACHE_H

#include "config.h"
#include "system.h"
#include "metadata.h"
#include "settings.h"

/**
 Note: When adding new tags, make sure to update index_entry_ec and tags_str in 
 tagcache.c and bump up the header version too.
 */
enum tag_type { tag_artist = 0, tag_album, tag_genre, tag_title,
    tag_filename, tag_composer, tag_comment, tag_albumartist, tag_grouping, tag_year,
    tag_discnumber, tag_tracknumber, tag_virt_canonicalartist, tag_bitrate, tag_length,
    tag_playcount, tag_rating, tag_playtime, tag_lastplayed, tag_commitid, tag_mtime,
    tag_lastelapsed, tag_lastoffset,
    /* Real tags end here, count them. */
    TAG_COUNT,
    /* Virtual tags */
    tag_virt_basename=TAG_COUNT,
    tag_virt_length_min, tag_virt_length_sec,
    tag_virt_playtime_min, tag_virt_playtime_sec,
    tag_virt_entryage, tag_virt_autoscore,
    TAG_COUNT_ALL};

/* How many entries to fetch to the seek table at once while searching. */
#define SEEK_LIST_SIZE 32

#define TAGCACHE_MAX_FILTERS 4
#define TAGCACHE_MAX_CLAUSES 32

/* Tag to be used on untagged files. */
#define UNTAGGED "<Untagged>"
/* Maximum length of a single tag. */
#define TAG_MAXLEN (MAX_PATH*2)
/* buffer size for all the (stack allocated & static) buffers handling tc data */
#define TAGCACHE_BUFSZ (TAG_MAXLEN+32)

/* Numeric tags (we can use these tags with conditional clauses). */
#define TAGCACHE_NUMERIC_TAGS ((1LU << tag_year) | (1LU << tag_discnumber) | \
    (1LU << tag_tracknumber) | (1LU << tag_length) | (1LU << tag_bitrate) | \
    (1LU << tag_playcount) | (1LU << tag_rating) | (1LU << tag_playtime) | \
    (1LU << tag_lastplayed) | (1LU << tag_commitid) | (1LU << tag_mtime) | \
    (1LU << tag_lastelapsed) | (1LU << tag_lastoffset) | \
    (1LU << tag_virt_length_min) | (1LU << tag_virt_length_sec) | \
    (1LU << tag_virt_playtime_min) | (1LU << tag_virt_playtime_sec) | \
    (1LU << tag_virt_entryage) | (1LU << tag_virt_autoscore))

#define TAGCACHE_IS_NUMERIC(tag) (BIT_N(tag) & TAGCACHE_NUMERIC_TAGS)

enum clause { clause_none, clause_is, clause_is_not, clause_gt, clause_gteq,
    clause_lt, clause_lteq, clause_contains, clause_not_contains, 
    clause_begins_with, clause_not_begins_with, clause_ends_with, clause_not_ends_with, 
	clause_oneof, clause_begins_oneof, clause_ends_oneof, clause_contains_oneof, 
	clause_not_oneof, clause_not_begins_oneof, clause_not_ends_oneof, clause_not_contains_oneof,
    clause_logical_or };

struct tagcache_stat {
    char db_path[MAX_PATHNAME+1];  /* Path to DB root directory */

    bool initialized;        /* Is tagcache currently busy? */
    bool readyvalid;         /* Has tagcache ready status been ascertained */
    bool ready;              /* Is tagcache ready to be used? */
    bool ramcache;           /* Is tagcache loaded in ram? */
    bool commit_delayed;     /* Has commit been delayed until next reboot? */
    bool econ;               /* Is endianess correction enabled? */
    volatile bool syncscreen;/* Synchronous operation with debug screen? */
    volatile const char 
        *curentry;           /* Path of the current entry being scanned. */

    int  commit_step;        /* Commit progress */
    int  ramcache_allocated; /* Has ram been allocated for ramcache? */
    int  ramcache_used;      /* How much ram has been really used */
    int  progress;           /* Current progress of disk scan */
    int  processed_entries;  /* Scanned disk entries so far */
    int  total_entries;      /* Total entries in tagcache */
    int  queue_length;       /* Command queue length */
    int  generation;         /* Bumped once a scan has added or removed
                                entries and the RAM copy is back: readers
                                holding lists of the database redo them */
    volatile bool updating;  /* an update scan is running */
    /* the update scans since boot, for the shell's journal */
    int  scans;              /* scans run */
    long scan_ticks;         /* the last one's length */
    int  commit_result;      /* the last commit's, enum tc_commit */
    long commit_buffer;      /* bytes it could borrow */
    bool commit_playing;     /* borrowed beside playback, unheld only */
    long commit_needed;      /* bytes an index wanted, when too few */
    bool commit_ram;         /* borrowed the RAM copy's block */
    /* the RAM copy's last load, for the shell's journal */
    int  ram_result;         /* enum tc_ram */
    int  ram_loads;          /* loads tried since boot */
    long ram_wanted;         /* bytes the database takes in RAM */
    long ram_block;          /* bytes of the block it got, its room to
                                grow included; 0 when it got none */
    long ram_free;           /* bytes free then, when it got none */
    /* where the database thread is, since when, and how long each of
       its phases took last (enum tc_phase), for the shell's journal */
    int  phase;
    long phase_tick;
    long phase_ticks[9];
    int audio_holds;         /* the scan's holds behind the audio buffer */
    int deleted_lookups;     /* files the check for gone ones looked up */
    /* the same for the last update that ran to its end: the log is
       written on USB, which often meets a scan just restarted */
    long last_ticks[9];
    int last_holds;
    /* files looked up by their path since boot: found on the RAM copy, not
       there (nor on disk then), and sent to the search through the
       filename tag on disk, the copy not loaded */
    int find_ram, find_none, find_disk;
    /* the last update scan's files: already in, changed (re-added), new,
       and those it could not look up, the database not ready */
    int  scan_same, scan_changed, scan_new, scan_unready;
    int  rebuilds;           /* rebuilds asked for and run since boot */
    /* the database's readiness dropped: how often, the last time why
       (enum tc_unready) and on which tag file, and the open() result */
    int  unready_count, unready_why, unready_tag, unready_rc;

    //const char *uimessage;   /* Pending error message. Implement soon. */
};

enum tc_commit {
    TC_COMMIT_NONE,          /* no commit yet */
    TC_COMMIT_OK,            /* new entries written */
    TC_COMMIT_NOTHING,       /* the scan found no new file */
    TC_COMMIT_NOBUF,         /* no buffer to borrow: next boot */
    TC_COMMIT_SMALLBUF,      /* a buffer too small: next boot */
    TC_COMMIT_CANCELLED,     /* stopped or postponed */
    TC_COMMIT_FAILED,        /* a file error */
};

enum tc_phase {
    TC_PH_IDLE,
    TC_PH_BOOT_COMMIT,       /* entries a previous boot left to commit */
    TC_PH_DELETED,           /* the update scan's check for gone files */
    TC_PH_SCAN,              /* its walk for new ones */
    TC_PH_COMMIT,
    TC_PH_READERS,           /* waiting for searches on the RAM copy */
    TC_PH_DIRCACHE,          /* waiting for the dircache's build */
    TC_PH_RAM_LOAD,          /* reading the RAM copy in */
    TC_PH_AUDIO,             /* the scan held while the audio buffer fills */
};

enum tc_unready {
    TC_UNREADY_NONE,
    TC_UNREADY_TAG_OPEN,     /* a tag file would not open */
    TC_UNREADY_TAG_HEADER,   /* nor read its header */
    TC_UNREADY_MASTER_OPEN,  /* the master index would not open */
    TC_UNREADY_RAM_LOAD,     /* the RAM copy failed to load */
    TC_UNREADY_REMOVED,      /* the database removed for a rebuild */
};

enum tc_ram {
    TC_RAM_NONE,             /* no load tried */
    TC_RAM_LOADED,           /* in RAM */
    TC_RAM_NOMEM,            /* its allocation failed */
    TC_RAM_NOREAD,           /* reading it in failed */
};

enum source_type {source_constant, 
                  source_runtime, 
                  source_current_path /* dont add items after this.
                                       it is used as an index 
                                       into id3_to_search_mapping */
                 };

struct tagcache_search_clause
{
    int tag;
    int type;
    bool numeric;
    int source;
    long numeric_data;
    char *str;
};

struct tagcache_seeklist_entry {
    int32_t seek;
    int32_t flag;
    int32_t idx_id;
};

struct tagcache_search {
    /* For internal use only. */
    int fd, masterfd;
    int idxfd[TAG_COUNT];
    struct tagcache_seeklist_entry seeklist[SEEK_LIST_SIZE];
    int seek_list_count;
    int32_t filter_tag[TAGCACHE_MAX_FILTERS];
    int32_t filter_seek[TAGCACHE_MAX_FILTERS];
    int filter_count;
    struct tagcache_search_clause *clause[TAGCACHE_MAX_CLAUSES];
    int clause_count;
    int list_position;
    int seek_pos;
    long position;
    int entry_count;
    bool valid;
    bool initialized;
    uint32_t *unique_list;
    int unique_list_capacity;
    int unique_list_count;

    /* Exported variables. */
    bool ramsearch;      /* Is ram copy of the tagcache being used. */
    bool ramresult;      /* False if result is not static, and must be copied.
                            Currently always false since ramresult buffer is
                            movable */
    int type;            /* The tag type to be searched. Only nonvirtual tags */
    char *result;        /* The result data for all tags. */
    int result_len;      /* Length of the result including \0 */
    int32_t result_seek; /* Current position in the tag data. */
    int32_t idx_id;      /* Entry number in the master index. */
};

#ifdef __PCTOOL__
void tagcache_reverse_scan(void);
/* call this directly instead of tagcache_build in order to not pull
 * on global_settings */
void do_tagcache_build(const char *path[]);
#endif

const char* tagcache_tag_to_str(int tag);

bool tagcache_find_index(struct tagcache_search *tcs, const char *filename);
bool tagcache_check_clauses(struct tagcache_search *tcs,
                            struct tagcache_search_clause **clause, int count);
bool tagcache_search(struct tagcache_search *tcs, int tag);
void tagcache_search_set_uniqbuf(struct tagcache_search *tcs,
                                 void *buffer, long length);
bool tagcache_search_add_filter(struct tagcache_search *tcs,
                                int tag, int seek);
bool tagcache_search_add_clause(struct tagcache_search *tcs,
                                struct tagcache_search_clause *clause);
bool tagcache_get_next(struct tagcache_search *tcs, char *buf, long size);
bool tagcache_retrieve(struct tagcache_search *tcs, int idxid, 
                       int tag, char *buf, long size);
void tagcache_search_finish(struct tagcache_search *tcs);
long tagcache_get_numeric(const struct tagcache_search *tcs, int tag);
long tagcache_increase_serial(void);
bool tagcache_import_changelog(void);
bool tagcache_create_changelog(struct tagcache_search *tcs);
void tagcache_update_numeric(int idx_id, int tag, long data);
/* An entry marked played or not by hand: its play count 1 or 0 and its
 * resume point cleared, in one queued command and one write of the entry. */
void tagcache_mark_played(int idx_id, bool played);
/* Room for n more of those without waiting on the queue's flush; none,
 * and the flush is asked for now rather than at the disk's next idle. */
bool tagcache_commands_room(int n);
/* The same, the caller's own thread writing the queue out when it takes
 * that: for when the database's is not there to, a host on the cable or
 * the power going. False: a commit holds the index. */
bool tagcache_commands_make_room(int n);
/* What the queue holds written now by the database's thread, not at the
 * disk's next idle: for what the user asked for by hand, which a reset
 * before that idle would lose. Wakes a sleeping disk. */
void tagcache_commands_write(void);
bool tagcache_modify_numeric_entry(struct tagcache_search *tcs, 
                                   int tag, long data);

struct tagcache_stat* tagcache_get_stat(void);
int tagcache_get_commit_step(void);
bool tagcache_commit_busy(void);
void tagcache_commit_postpone(void);
bool tagcache_prepare_shutdown(void);
void tagcache_shutdown(void);
void tagcache_remove_statefile(void);

void tagcache_screensync_event(void);
void tagcache_screensync_enable(bool state);

#ifdef HAVE_TC_RAMCACHE
bool tagcache_is_in_ram(void);
#ifdef HAVE_DIRCACHE
bool tagcache_fill_tags(struct mp3entry *id3, const char *filename);
#endif
#endif
void tagcache_commit_finalize(void);
void tagcache_init(void) INIT_ATTR;
bool tagcache_is_initialized(void);
bool tagcache_is_fully_initialized(void);
bool tagcache_is_usable(void);
void tagcache_start_scan(void);
void tagcache_stop_scan(void);
bool tagcache_update(void);
bool tagcache_rebuild(void);
int tagcache_get_max_commit_step(void);
#endif
#endif
