/***************************************************************************
 *             __________               __   ___.
 *   Open      \______   \ ____   ____ |  | _\_ |__   _______  ___
 *   Source     |       _//  _ \_/ ___\|  |/ /| __ \ /  _ \  \/  /
 *   Jukebox    |    |   (  <_> )  \___|    < | \_\ (  <_> > <  <
 *   Firmware   |____|_  /\____/ \___  >__|_ \|___  /\____/__/\_ \
 *                     \/            \/     \/    \/            \/
 *
 * Copyright (C) 2026 by the Rockbox iPod 6G fork
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 *
 * This software is distributed on an "AS IS" basis, WITHOUT WARRANTY
 * OF ANY KIND, either express or implied.
 *
 ****************************************************************************/

/* The host's own file calls, reached under names of their own.
 *
 * A simulator build renames open(), read() and the rest to sim_*, which
 * is how the shell's files reach the simulator's sandbox. The tests have
 * no sandbox, so something has to answer those names with the real
 * thing -- and it cannot be a file that carries the renaming, since the
 * body would be renamed with the head. This file carries no Rockbox
 * header at all; fake.c, which does, forwards to it. */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/stat.h>

int host_open(const char *path, int flag, int mode)
{
    return open(path, flag, mode);
}

int host_close(int fd) { return close(fd); }
long host_read(int fd, void *buf, unsigned long n) { return read(fd, buf, n); }
long host_write(int fd, const void *buf, unsigned long n) { return write(fd, buf, n); }
long host_lseek(int fd, long off, int whence) { return lseek(fd, off, whence); }
int host_remove(const char *path) { return remove(path); }
int host_rename(const char *from, const char *to) { return rename(from, to); }
int host_mkdir(const char *path) { return mkdir(path, 0777); }
int host_rmdir(const char *path) { return rmdir(path); }

int host_exists(const char *path) { return access(path, F_OK) == 0; }

/* the size and the date of the entry `name` of an open folder */
int host_dirinfo(void *d, const char *name, long *size, long *mtime)
{
    struct stat st;
    if (fstatat(dirfd((DIR *)d), name, &st, 0) != 0)
        return -1;
    *size = (long)st.st_size;
    *mtime = (long)st.st_mtime;
    return 0;
}

/* a file given the date t */
int host_dated(const char *path, long t)
{
    struct timespec ts[2] = { { t, 0 }, { t, 0 } };
    return utimensat(AT_FDCWD, path, ts, 0);
}

void *host_opendir(const char *path) { return opendir(path); }
int host_closedir(void *d) { return closedir((DIR *)d); }

/* the next entry's name, NULL at the end */
const char *host_readdir(void *d)
{
    struct dirent *e = readdir((DIR *)d);
    return e ? e->d_name : NULL;
}

/* a folder emptied and made again: a test owns its files */
int host_wipe(const char *path)
{
    char cmd[1024];
    snprintf(cmd, sizeof(cmd), "rm -rf '%s' && mkdir -p '%s'", path, path);
    return system(cmd);
}
