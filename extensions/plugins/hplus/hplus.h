/* SPDX-License-Identifier: MIT */
#ifndef Z72_HPLUS_H
#define Z72_HPLUS_H
#include "z72.h"

int hplus_install(void);
int hplus_enabled(void);
void hplus_shutter(z72_u32 event);

/* Shared by the electronic and mechanical shutter boosts. */
int hplus_interval_install(void);
int hplus_fx_raw_burst(void);

int mechanical_hplus_install(void);
int mechanical_hplus_enabled(void);
z72_u32 mechanical_hplus_interval(z72_u32 caller,z72_u32 rate,z72_u32 depth,z72_u32 stock);

static inline z72_u32 micros(void)
{
    unsigned long long stamp;
    ((void (*)(unsigned long long *))0x103a30f1u)(&stamp);
    return (z72_u32)stamp;
}
#endif
