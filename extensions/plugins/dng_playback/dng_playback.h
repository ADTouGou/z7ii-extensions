/* SPDX-License-Identifier: MIT */
#ifndef Z72_DNG_PLAYBACK_H
#define Z72_DNG_PLAYBACK_H
#include "z72.h"

/* Offsets in the 64-byte catalogue object. The firmware uses the low eleven type bits. */
enum { DNG_PREFIX=0x18, DNG_TYPES=0x1c, DNG_FLAG=0x8000 };

int dng_playback_ready(void); /* Nonzero while the camera accepts DNG files in DCIM. */
/* Read a card folder (0: all of them) again after a DNG was added to it. */
void dng_playback_refresh(z72_u32 card,z72_u32 folder);
#endif
