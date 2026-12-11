/***************************************************************************
 * Podcasts: database-driven episode browser with per-episode state.
 *
 * This program is free software; you can redistribute it and/or
 * modify it under the terms of the GNU General Public License
 * as published by the Free Software Foundation; either version 2
 * of the License, or (at your option) any later version.
 ****************************************************************************/
#ifndef _PODCASTS_H_
#define _PODCASTS_H_

#ifdef HAVE_TAGCACHE
int podcasts_screen(void *param);
void podcasts_init(void);
/* re-apply global_settings.podcast_speed to the running track */
void podcasts_apply_speed(void);
#else
static inline void podcasts_init(void) { }
#endif

#endif
