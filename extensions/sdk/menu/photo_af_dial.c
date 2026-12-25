/* SPDX-License-Identifier: MIT */
#include "photo_af.h"
#include "display_state.h"
#include "inline_call.h"
#define WORD Z72_DISPLAY_WORD
#define CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))


enum {
    AF_DIAL_MODE=0xb1811ee9u, AF_DIAL_AF_MODE=12,
    AF_DIAL_TASK=0xb1f7cf00u, AF_DIAL_TASK_NATIVE=0x1029ee75u,
    AF_DIAL_ROWS=0xb1816c9cu, AF_DIAL_STOCK=14,
    AF_DIAL_OVERLAY=0xb182389cu, AF_DIAL_OVERLAY_ALT=0xb18238c0u,
    AF_DIAL_OVERLAY_NATIVE=0x104ec0a3u, AF_DIAL_OVERLAY_ALT_NATIVE=0x104ec125u,
    AF_DIAL_UPDATE_OFFSET=0x1c
};

/* Patch only the packet handler's AF-mode call. Its return instructions
 * also serve the empty packet and the other dial route. The island uses
 * the last aligned block of the zero padding before the service image. */
static const struct z72_inline_site af_dial_call={
    .site=0x102a5a40u,.original=0xfb0bf7f7u,.continuation=0xbd7c4628u,.island=0x100fffc0u
};

static int af_dial_pending;
static z72_u32 af_dial_waiting=1;

static z72_u32 af_dial_photo(void)
{
    z72_u32 app=*(volatile unsigned char *)0xb1821b18u;
    if (app && app!=0x18 && app!=0x1a) return 0;
    z72_u32 active=WORD(0xb202f728u+4*app);
    return !WORD(0xb25519b8u) && !CALL(0x1063c7d5u,z72_u32,z72_u32)(0x168c) &&
        active==(!app ? 0xb1821b1cu : app==0x18 ? AF_DIAL_OVERLAY : AF_DIAL_OVERLAY_ALT);
}

static void af_dial_dispatch(int main,int sub)
{
    if (*(volatile unsigned char *)AF_DIAL_MODE==AF_DIAL_AF_MODE && af_dial_photo()) {
        if (z72_photo_af_picker_available()) {
            z72_u32 swapped=CALL(0x10360bcfu,z72_u32,z72_u32)(0x1169)==1;
            int steps=swapped ? main : sub;
            if (steps) {
                /* The property worker keeps the focus-mode dial. The GUI task
                 * owns the AF area selection and SD configuration. */
                CALL(0x1029c951u,void,int,int)(swapped ? 0 : main,swapped ? sub : 0);
                __atomic_fetch_add(&af_dial_pending,steps,__ATOMIC_RELEASE);
                return;
            }
        }
    }
    CALL(0x1029d05bu,void,int,int)(main,sub);
}

static void af_dial_update(void)
{
    int steps=__atomic_exchange_n(&af_dial_pending,0,__ATOMIC_ACQ_REL);
    if (!steps || !af_dial_photo()) return;
    z72_u32 ids[Z72_AF_CHOICES];
    z72_u32 count=z72_photo_af_available_targets(ids);
    if (!count) return;
    const volatile z72_u32 (*rows)[4]=(const volatile z72_u32 (*)[4])AF_DIAL_ROWS;
    z72_u32 current=z72_photo_af_index(ids,count),enabled=0,choices=0;
    for (z72_u32 i=0;i<count;++i) {
        /* Retain native dial limits. Wide-L and Auto have multiple rows.
         * A single enabled subtype is enough for the merged area. */
        int available=ids[i]>Z72_AF_NATIVE;
        for (z72_u32 r=0;!available && r<AF_DIAL_STOCK;++r)
            if (rows[r][0]==z72_photo_af_native_area(ids[i]) && rows[r][3]) available=1;
        if (available) {
            enabled|=1u<<i;
            ++choices;
        }
    }
    if (!choices) return;
    z72_u32 next=current;
    z72_u32 stride=steps<0 ? count-1 : 1;
    z72_u32 moves=steps<0 ? 0u-(z72_u32)steps : (z72_u32)steps;
    /* A disabled current row still needs one detent to reach the ring. */
    z72_u32 first=!(enabled&(1u<<current)),rounds;
    moves-=first;
    __asm__ (".arch_extension idiv\n\tudiv %0,%1,%2" : "=r"(rounds) : "r"(moves),"r"(choices));
    moves-=rounds*choices;
    moves+=first;
    for (z72_u32 move=0;move<moves;++move) {
        do {
            next+=stride;
            if (next>=count) next-=count;
        } while (!(enabled&(1u<<next)));
    }
    if (next!=current) z72_photo_af_select(ids[next]);
}

static void af_dial_overlay_update(void)
{
    af_dial_update();
    CALL(AF_DIAL_OVERLAY_NATIVE,void,void)();
}

static void af_dial_overlay_alt_update(void)
{
    af_dial_update();
    CALL(AF_DIAL_OVERLAY_ALT_NATIVE,void,void)();
}

static void af_dial_install(void)
{
    z72_u32 task=WORD(AF_DIAL_TASK);
    if (!task || !WORD(AF_DIAL_OVERLAY+AF_DIAL_UPDATE_OFFSET) ||
        !WORD(AF_DIAL_OVERLAY_ALT+AF_DIAL_UPDATE_OFFSET)) return;
    if (task!=AF_DIAL_TASK_NATIVE ||
        WORD(AF_DIAL_OVERLAY+AF_DIAL_UPDATE_OFFSET)!=AF_DIAL_OVERLAY_NATIVE ||
        WORD(AF_DIAL_OVERLAY_ALT+AF_DIAL_UPDATE_OFFSET)!=AF_DIAL_OVERLAY_ALT_NATIVE) {
        af_dial_waiting=0;
        return;
    }
    enum z72_inline_result result=z72_inline_call_install(&af_dial_call,(z72_u32)af_dial_dispatch);
    if (result==Z72_INLINE_BUSY) return;
    af_dial_waiting=0;
    if (result==Z72_INLINE_READY) {
        WORD(AF_DIAL_OVERLAY+AF_DIAL_UPDATE_OFFSET)=(z72_u32)af_dial_overlay_update;
        WORD(AF_DIAL_OVERLAY_ALT+AF_DIAL_UPDATE_OFFSET)=(z72_u32)af_dial_overlay_alt_update;
    }
}

void z72_photo_af_dial_update(void)
{
    if (!z72_photo_af_count()) return;
    if (af_dial_waiting) af_dial_install();
    af_dial_update();
}
