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

/* A control fifo, so that the simulator can be driven without a keyboard on
   it, and therefore without a window on the host's desktop: run it with
   SDL_VIDEODRIVER=offscreen and write commands into the fifo named by --ctrl.
   One command per line, each one the host key an operator would press:

     key <name> [hold_ms]   press, then release, e.g. `key Keypad_5`
     down <name>            the two halves of a long press
     up <name>
     delay <ms>             a pause, in the stream's order
     stall <ms>             the button queue's reader kept from it that long
     quit                   shut the simulator down

   Key names are SDL's own (`Keypad_5`, `Down`, `Return`, `Escape`, `F1`),
   case-insensitive, an underscore standing for the space in `Keypad 5`;
   the simulator's key map turns them into buttons, so `Keypad_0` takes a
   screendump like it does in a window. Each line is echoed on stdout as
   `ctrl: <line>` once carried out.

   Unix hosts only; elsewhere --ctrl says so and the simulator keeps to its
   keyboard. */

#include <stdio.h>
#include "config.h"
#include "ctrl-sdl.h"

const char *sim_ctrl_path = NULL;

#ifdef __unix__

#include <SDL.h>
#include <SDL_thread.h>
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "strlcpy.h"

/* A press shorter than this can fall between two button polls (100 Hz) */
#define CTRL_HOLD_MS   80
#define CTRL_LINE_MAX  256

static int ctrl_fd = -1;

/* The pins behind `batt` and `clock`, owned by the simulated battery
   (uisimulator/common/powermgmt-sim.c) and clock (target/hosted/rtc.c) */
extern void sim_battery_pin(int pct, int charge);
extern int sim_clock_pin;
#ifdef HAVE_PANIC_RECORD
/* The one behind `stall`, owned by the stall record (kernel/stall.c) */
extern volatile int sim_stall_ms;
#endif

static void ctrl_key(SDL_Keycode key, bool pressed)
{
    SDL_Event event;

    memset(&event, 0, sizeof(event));
    event.type = pressed ? SDL_KEYDOWN : SDL_KEYUP;
    event.key.timestamp = SDL_GetTicks();
    event.key.state = pressed ? SDL_PRESSED : SDL_RELEASED;
    event.key.keysym.sym = key;
    event.key.keysym.scancode = SDL_GetScancodeFromKey(key);
    SDL_PushEvent(&event);
}

static void ctrl_quit(void)
{
    SDL_Event event;

    memset(&event, 0, sizeof(event));
    event.type = SDL_QUIT;
    SDL_PushEvent(&event);
}

static void ctrl_line(char *line)
{
    char echo[CTRL_LINE_MAX];
    char *save = NULL;
    char *cmd, *arg, *opt, *c;
    SDL_Keycode key;

    strlcpy(echo, line, sizeof(echo));

    cmd = strtok_r(line, " \t\r", &save);
    if (!cmd || *cmd == '#')
        return;
    arg = strtok_r(NULL, " \t\r", &save);
    opt = strtok_r(NULL, " \t\r", &save);

    if (!strcmp(cmd, "quit"))
    {
        ctrl_quit();
    }
    else if (!strcmp(cmd, "delay"))
    {
        if (!arg)
        {
            printf("ctrl: delay needs a duration\n");
            return;
        }
        SDL_Delay(atoi(arg));
    }
#ifdef HAVE_PANIC_RECORD
    else if (!strcmp(cmd, "stall"))
    {
        if (!arg)
        {
            printf("ctrl: stall needs a duration\n");
            return;
        }
        sim_stall_ms = atoi(arg);
    }
#endif
    else if (!strcmp(cmd, "batt"))
    {
        if (!arg)
        {
            printf("ctrl: batt needs a percentage or 'auto'\n");
            return;
        }
        if (!strcmp(arg, "auto"))
            sim_battery_pin(-1, 0);
        else
            sim_battery_pin(atoi(arg), opt && !strcmp(opt, "charge"));
    }
    else if (!strcmp(cmd, "clock"))
    {
        int h, m;
        if (!arg)
        {
            printf("ctrl: clock needs HH:MM or 'auto'\n");
            return;
        }
        if (!strcmp(arg, "auto"))
            sim_clock_pin = -1;
        else if (sscanf(arg, "%d:%d", &h, &m) == 2
                 && h >= 0 && h < 24 && m >= 0 && m < 60)
            sim_clock_pin = h * 60 + m;
        else
        {
            printf("ctrl: no such time '%s'\n", arg);
            return;
        }
    }
    else if (!strcmp(cmd, "key") || !strcmp(cmd, "down") || !strcmp(cmd, "up"))
    {
        if (!arg)
        {
            printf("ctrl: %s needs a key name\n", cmd);
            return;
        }
        for (c = arg; *c; c++) /* `Keypad_5` is SDL's `Keypad 5` */
            if (*c == '_')
                *c = ' ';
        key = SDL_GetKeyFromName(arg);
        if (key == SDLK_UNKNOWN)
        {
            printf("ctrl: no such key '%s'\n", arg);
            return;
        }
        ctrl_key(key, strcmp(cmd, "up") != 0);
        if (!strcmp(cmd, "key"))
        {
            SDL_Delay(opt ? atoi(opt) : CTRL_HOLD_MS);
            ctrl_key(key, false);
        }
    }
    else
    {
        printf("ctrl: no such command '%s'\n", cmd);
        return;
    }

    printf("ctrl: %s\n", echo);
    fflush(stdout);
}

static int ctrl_thread(void *param)
{
    char buf[CTRL_LINE_MAX];
    size_t len = 0;

    (void)param;

    while (1)
    {
        char *nl;
        ssize_t got = read(ctrl_fd, buf + len, sizeof(buf) - 1 - len);

        if (got < 0)
        {
            if (errno == EINTR)
                continue;
            printf("ctrl: %s: %s\n", sim_ctrl_path, strerror(errno));
            break;
        }
        if (got == 0) /* no writer; the fifo is held open for the next one */
        {
            SDL_Delay(10);
            continue;
        }

        len += got;
        buf[len] = '\0';
        while ((nl = strchr(buf, '\n')))
        {
            size_t rest;

            *nl = '\0';
            ctrl_line(buf);
            rest = len - (nl + 1 - buf);
            memmove(buf, nl + 1, rest + 1);
            len = rest;
        }
        if (len == sizeof(buf) - 1) /* a line nobody can mean: drop it */
            len = 0;
    }

    return 0;
}

void sim_ctrl_init(void)
{
    struct stat st;

    if (!sim_ctrl_path)
        return;

    if (stat(sim_ctrl_path, &st) < 0)
    {
        if (mkfifo(sim_ctrl_path, 0600) < 0)
        {
            printf("ctrl: %s: %s\n", sim_ctrl_path, strerror(errno));
            return;
        }
    }
    else if (!S_ISFIFO(st.st_mode))
    {
        printf("ctrl: %s is not a fifo\n", sim_ctrl_path);
        return;
    }

    /* read-write, so that reads block between two writers instead of
       returning end of file over and over */
    ctrl_fd = open(sim_ctrl_path, O_RDWR);
    if (ctrl_fd < 0)
    {
        printf("ctrl: %s: %s\n", sim_ctrl_path, strerror(errno));
        return;
    }

    if (!SDL_CreateThread(ctrl_thread, "rockbox ctrl", NULL))
    {
        printf("ctrl: %s\n", SDL_GetError());
        close(ctrl_fd);
        ctrl_fd = -1;
        return;
    }

    printf("Control fifo: %s\n", sim_ctrl_path);
    fflush(stdout);
}

#else /* a fifo is a unix thing; elsewhere the simulator stays keyboard-driven */

void sim_ctrl_init(void)
{
    if (sim_ctrl_path)
        printf("ctrl: a control fifo needs a unix host\n");
}

#endif /* __unix__ */
