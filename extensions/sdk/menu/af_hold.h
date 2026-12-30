/* SPDX-License-Identifier: MIT */
#ifndef Z72_AF_HOLD_H
#define Z72_AF_HOLD_H
#include "f2_menu.h"

/* A native subject row and an extension can share both backing properties.
 * Keep the actual target and the live preset override as well as both rows. */
struct z72_af_selection {
    z72_u32 id,subject,area,wide,automatic;
};

struct z72_af_hold {
    /* Input publishes a sequence number for each key until its release. */
    z72_u32 sequence,keys[Z72_F2_BUTTONS];
    /* GUI task only. */
    z72_u32 owner,slot,focus,revision;
    struct z72_af_selection original,applied;
};

void z72_af_hold_key(struct z72_af_hold *hold,z72_u32 button,int down,int press);
void z72_af_hold_cancel(struct z72_af_hold *hold);
/* Call only from the GUI in the corresponding live-view context. A nonzero
 * return defers any pending cycle until the temporary selection is gone. */
int z72_af_hold_update(struct z72_af_hold *hold,z72_u32 bank,z72_u32 (*target)(z72_u32 button));
#endif
