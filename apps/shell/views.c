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

/* The table of the views, and the four questions the interface asks of
   it. No view is named anywhere else but where it is opened. */

#include "plugin.h"
#include "shell/shell_internal.h"
#include "shell/views.h"
#include "shell/clock.h"
#include "shell/diskuse.h"
#include "shell/eq.h"
#include "shell/keyboard.h"
#include "shell/legal.h"
#include "shell/trackinfo.h"

static const struct view *const views[] = {
    [V_CLOCK]   = &clk_view,
    [V_STORAGE] = &stor_view,
    [V_EQ]      = &eq_view,
    [V_INFO]    = &info_view,
    [V_KB]      = &kb_view,
    [V_LEGAL]   = &legal_view,
};

/* what a view computes once, at boot */
void views_init(void)
{
    kb_init();
}

bool view_over_np(void)
{
    const struct view *v = views[ui.view];
    return v && (v->over & VO_NP) && (ui.view != V_INFO || ui.info_np);
}

bool view_handle(long b)
{
    const struct view *v = views[ui.view];
    if (!v || (ui.np_open && !view_over_np()) || (ui.qs_open && !(v->over & VO_QS)))
        return false;
    return v->handle(b);
}

void view_draw(int view, int dx, int alpha)
{
    views[view]->draw(dx, alpha);
}

bool view_moving(unsigned long now)
{
    const struct view *v = views[ui.view];
    return v && v->moving && v->moving(now);
}

void views_stop(void)
{
    for (unsigned i = 0; i < ARRAYLEN(views); i++)
        if (views[i] && views[i]->stop)
            views[i]->stop();
}

unsigned views_step(void)
{
    unsigned f = 0;
    for (unsigned i = 0; i < ARRAYLEN(views); i++)
        if (views[i] && views[i]->step)
            f |= views[i]->step();
    return f;
}
