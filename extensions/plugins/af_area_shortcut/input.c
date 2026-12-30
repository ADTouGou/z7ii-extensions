/* SPDX-License-Identifier: MIT */
#include "shortcut.h"
#include "af_hold.h"
#define CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))

typedef z72_u32 u32;
static u32 pending[Z72_F2_BUTTONS];
static struct z72_af_hold hold;

static void cancel_pending(void)
{
    z72_af_hold_cancel(&hold);
    for (u32 i=0;i<Z72_F2_BUTTONS;++i)
        if (__atomic_load_n(&pending[i],__ATOMIC_RELAXED))
            __atomic_store_n(&pending[i],0,__ATOMIC_RELEASE);
}

/* Start after the actual area, even if it is unchecked or was chosen by
 * another button. The AF picker already applies the focus and camera limits. */
static u32 cycle_next(u32 mask)
{
    u32 ids[Z72_AF_MAX];
    u32 count=z72_photo_af_cycle_targets(ids);
    if (!count) return 0;
    u32 current=z72_photo_af_current(),start=0;
    for (u32 i=0;i<count;++i)
        if (ids[i]==current) start=i+1;
    for (u32 i=0;i<count;++i) {
        if (start==count) start=0;
        u32 id=ids[start++];
        if (id!=current && (mask&af_cycle_bit(id))) return id;
    }
    return 0;
}

static void af_shortcut_input(z72_u32 packet)
{
    /* The input callback precedes the GUI task. Capture only; never change
     * properties or write the CFG here. Native assignment None still reaches
     * this callback. +10/+38/+24 are press edges, not the held-state words. */
    if (!packet || !z72_f2_photo_context()) {
        cancel_pending();
        return;
    }
    for (u32 i=0;i<Z72_F2_BUTTONS;++i) {
        int press=z72_f2_pressed(packet,i) && !z72_f2_was_held(packet,i);
        int fixed=press && af_shortcut_target(i);
        z72_af_hold_key(&hold,i,z72_f2_held(packet,i),fixed);
        if (press && !fixed && (af_cycle_mask(i) || af_subject_cycle_mask(i)))
            __atomic_fetch_add(&pending[i],1u,__ATOMIC_RELEASE);
    }
}

static u32 fixed_target(u32 button)
{
    return z72_f2_active_target(&af_action,button);
}

/* A menu can take over the normal photo input path before button-up.
 * This earlier observer only retires holds, never starts a shortcut. */
static void physical_release(u32 packet)
{
    for (u32 i=0;i<Z72_F2_BUTTONS;++i)
        if (__atomic_load_n(&hold.keys[i],__ATOMIC_RELAXED) && !z72_f2_held(packet,i))
            z72_af_hold_key(&hold,i,0,0);
}

/* Called on the existing GUI task before its native snapshot/layout pass.
 * Rendering congestion may defer a request; leaving photo live view cancels
 * it, so a menu, playback or movie transition cannot apply a stale shortcut. */
static void af_shortcut_update(void)
{
    if (!z72_f2_photo_context()) {
        cancel_pending();
        return;
    }
    for (u32 i=0;i<Z72_F2_BUTTONS;++i) {
        u32 presses=__atomic_load_n(&pending[i],__ATOMIC_RELAXED);
        if (!presses) continue;
        if (z72_af_bank()!=Z72_AF_PHOTO || CALL(0x10580591u,u32,u32,u32)(0x44,0)) {
            cancel_pending();
            return;
        }
        /* Cycle relative to the user's area, never a temporary override. */
        z72_af_hold_cancel(&hold);
        if (z72_af_hold_update(&hold,Z72_AF_PHOTO,fixed_target)) return;
        if (CALL(0x106355a1u,u32,void)()) return;
        /* Consume one edge per GUI frame. Do not merge rapid presses while
         * a redraw is pending, or consume an edge cancelled by input. */
        if (!__atomic_compare_exchange_n(&pending[i],&presses,presses-1,0,
                                         __ATOMIC_ACQ_REL,__ATOMIC_RELAXED)) return;
        u32 mask=z72_f2_active_target(&af_cycle_action,i);
        u32 target=mask ? cycle_next(mask) : 0;
        if (!mask) {
            mask=z72_f2_active_target(&af_subject_cycle_action,i);
            if (mask) z72_photo_af_cycle_subject(mask);
        }
        if (target) z72_photo_af_select(Z72_AF_PHOTO,target);
        return;
    }
    z72_af_hold_update(&hold,Z72_AF_PHOTO,fixed_target);
}

__attribute__((visibility("hidden"))) const struct z72_feature z72_af_area_shortcut={
    .resources=&af_shortcut_resources,.f2=&af_action,.load_settings=af_shortcut_load,
    .observe_input=af_shortcut_input,.observe_raw_input=physical_release,.update_live=af_shortcut_update
};
