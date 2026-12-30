/* SPDX-License-Identifier: MIT */
#ifndef Z72_PIXEL_MERGE_ADOPT_H
#define Z72_PIXEL_MERGE_ADOPT_H

/* A merged DNG becomes a photo of its own. Its playback copy (a JPEG in DCIM) is appended to
 * the DNG as embedded previews, the DNG takes the place and the number of that JPEG, and the
 * JPEG goes away. Needs the dng_playback feature. */
#include "z72.h"

struct merge_picture;
struct z72_diagnostic_log;

enum { ADOPT_DONE, ADOPT_LATER, ADOPT_RETRY, ADOPT_SKIP };

/* The camera accepts DNG files in DCIM. */
int merge_adopt_ready(void);
/* Link worker only, for a DNG in Synthesis with a linked photo. parse: read the merged file
 * back, 0 if it is not one. Every step leaves a complete DNG and a photo that shows it, and
 * a later call continues after an interruption. */
unsigned merge_adopt(const char *path,const struct merge_picture *(*parse)(const char *path),
                     int (*stop_requested)(void));

#endif
