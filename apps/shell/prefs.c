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

/* The settings panels: Sound, Display, General and the panels over
   them, their rows, and the setting each row is bound to. */

#include "plugin.h"
#include "lang.h"
#include "mv.h"
#include "option_select.h"
#include "shell/shell_internal.h"
#include "shell/input.h"
#include "shell/npdraw.h"
#include "shell/rows.h"
#include "shell/prefs.h"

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
const struct pcat pcats[NPCATS] = {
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
        pcat_items[i].name = (const char *)str(pcats[i].lang);
        pcat_items[i].fit_w = -1;
    }
}
struct pstate pst[2];
int edit_p;          /* 0..256, row opening while the slider has the wheel */
struct tween tw_edit;    /* edit_p, sampled once a frame */

const char *prow_label(const struct prow *p)
{
    return p->text ? p->text : (const char *)str(p->lang);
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

/* the volume limit, a custom setting in the core: an int one here, so it
   slides, worded in the volume overlay's percent; none at the top */
static const char *vlim_format(char *buf, size_t size, int v, const char *unit)
{
    (void)unit;
    if (v >= sound_max(SOUND_VOLUME))
        return str(LANG_OFF);
    snprintf(buf, size, "%d%%", vol_pct(v));
    return buf;
}

/* a limit below the volume brings the volume down to it at once */
static void vlim_apply(int v)
{
    (void)v;
    sound_set(SOUND_VOLUME, global_status.volume);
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
    info.min = sound_min(SOUND_VOLUME);
    info.max = sound_max(SOUND_VOLUME);
    s.setting = &global_settings.volume_limit;
    return &s;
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
    snprintf(buf, size, "%d%%", v);
    return buf;
}
static void sw_apply(int v) { sound_set(SOUND_STEREO_WIDTH, v); }

/* Bass Depth, the core's bass enhancement, in its four steps */
static const char *pct_off_format(char *buf, size_t size, int v, const char *unit)
{
    (void)unit;
    if (!v)
        return str(LANG_OFF);
    snprintf(buf, size, "%d%%", v);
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
    const struct compressor_settings *c = &global_settings.compressor_settings;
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
    struct compressor_settings *c = &global_settings.compressor_settings;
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
    struct replaygain_settings *r = &global_settings.replaygain_settings;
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
    struct user_settings *gs = &global_settings;
    const struct settings_list *s = find_setting(&gs->battery_capacity);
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
    struct user_settings *gs = &global_settings;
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
    return find_setting((char *)gs + p->off);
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
        get_setting_info_for_bar(s, 0, &count, &val);
        for (int i = MIN(notches, MAX(1, count / 30)); i > 0; i--)
            panel_step_setting(s, dir);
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
    const struct user_settings *gs = &global_settings;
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
        memset(&ps->items[i], 0, sizeof(ps->items[i]));
        ps->items[i].name = prow_label(&ps->rows[i]);
        ps->set[i] = ps->rows[i].kind != P_SETTING ? NULL : prow_setting(&ps->rows[i]);
    }
    int s = 0;
    while (s < n->count - 1 && ps->rows[s].kind == P_HEADER)
        s++;
    n->sel = n->open_row = s;
    n->pos = s * 256;
}

/* Normalize Volume keeps from clipping, settings saved before it too */
void rg_keep_noclip(void)
{
    if (global_settings.replaygain_settings.type != REPLAYGAIN_OFF
        && !global_settings.replaygain_settings.noclip)
        sc_set(true);
}
