/* SPDX-License-Identifier: MIT */
#ifndef Z72_HPLUS_H
#define Z72_HPLUS_H
#include "z72.h"

int hplus_install(void);
int hplus_enabled(void);
void hplus_shutter(z72_u32 event);

/* Shared by the silent boost (capture.c) and the one for the mechanical and
 * front-curtain shutter (mechanical.c). The camera's shutter picks one of them. */
int hplus_fx_raw_burst(void);

/* turns.c. on: the next picture is boosted. */
int hplus_turns_install(void);
void hplus_turns(z72_u32 on,z72_u32 silent);
int hplus_boosted(void);
int hplus_room(void);
void hplus_new_press(void);

/* A boosted burst asked for a picture less than 0.6 s ago. Meanwhile our
 * subject detection stays off the second processor (subject_af_peer.c). */
void hplus_burst_asked(void);
int hplus_burst(void);

z72_u32 mechanical_hplus_interval(z72_u32 caller,z72_u32 rate,z72_u32 depth,z72_u32 stock);

static inline z72_u32 micros(void)
{
    unsigned long long stamp;
    ((void (*)(unsigned long long *))0x103a30f1u)(&stamp);
    return (z72_u32)stamp;
}
#endif
