/* SPDX-License-Identifier: MIT */
/* C 1.70 wide AF-S/AF-C fallback when the native subject list is still empty. */
#ifndef Z72_BIRD_WIDE_PHASE_H
#define Z72_BIRD_WIDE_PHASE_H

#include "inline_call.h"
#include "host_version.h"

#define WORD(a) (*(volatile u32 *)(a))
#define HALF(a) (*(volatile uint16_t *)(a))
enum {
    WORK=0xb21ade80u, FRAME=WORK+0x2b8u, MEAS=WORK+0xfb90u,
    CONTEXT=0xb1862da8u, FRAME_OWNERS=0xb21c3f00u, AF_GLOBAL=0xb18636a4u,
    GRID_ORIGIN=0xb21d922cu, GRID_PITCH=0xb21d921cu, GRID_LIMIT=0xb21d926cu,
    CANDIDATE_A=0xb21d8bdcu, MAX_CELLS=50, WIDE_RECT=0xb23cce18u
};

struct bird_wide_point {
    u32 epoch,tick,center,eye,head_size;
};
static struct bird_wide_point wide_point;
static u32 wide_point_lock;

/* AF image coordinates are 384 x 256. Both axes scale by 43/2 on the FX grid. */
static u32 wide_fx_point(u32 x,u32 y)
{
    if (x>=384u || y>=256u) return 0;
    return (x*43u/2u)|((y*43u/2u)<<16);
}

/* Called after the current gray image passed the patch check and the FD
 * record was written. A failed handoff invalidates the previous target. */
static void bird_wide_offer(u32 epoch,u32 tick,u32 job,const struct z72_subject_af_eye *eye)
{
    struct bird_wide_point point={0};
    if (WORD(job+0x1c4u)==1u && eye->target!=Z72_BIRD_BODY_FOLLOW) {
        u32 x=HALF(job+0x1c8u),y=HALF(job+0x1cau);
        point.epoch=epoch;
        point.tick=tick;
        point.center=wide_fx_point(x,y);
        if (eye->target==Z72_BIRD_HEAD) {
            point.head_size=wide_fx_point(HALF(job+0x1ccu),HALF(job+0x1ceu));
            if (eye->side) point.eye=wide_fx_point(x+eye->dx,y+eye->dy);
        }
    }
    if (__atomic_exchange_n(&wide_point_lock,1,__ATOMIC_ACQUIRE)) return;
    wide_point=point;
    __atomic_store_n(&wide_point_lock,0,__ATOMIC_RELEASE);
}

/* Accept only a measured first-stream cell. Verify the decoded and raw
 * tables refer to the same cell before using its own signed defocus. */
static int wide_cell(u32 table,u32 grid,u32 count,u32 point,u32 size)
{
    u32 x=point&65535u,y=point>>16;
    if (!point || x<HALF(MEAS+0x6cu) || x>=HALF(MEAS+0x70u) ||
        y<HALF(MEAS+0x6eu) || y>=HALF(MEAS+0x72u)) return -1;
    u32 origin=GRID_ORIGIN+grid*8u,pitch=GRID_PITCH+grid*4u,limit=GRID_LIMIT+grid*4u;
    u32 dx=HALF(pitch),dy=HALF(pitch+2u);
    if (!dx || !dy || x<HALF(origin) || y<HALF(origin+2u)) return -1;
    u32 col=z72_subject_af_div(x-HALF(origin),dx);
    u32 row=z72_subject_af_div(y-HALF(origin+2u),dy);
    if (col>=HALF(limit) || row>=HALF(limit+2u)) return -1;
    u32 cell=col|(row<<16),best=0xffffffffu;
    int nearest=-1;
    for (u32 i=0;i<count;++i) {
        u32 entry=CANDIDATE_A+16u*i;
        u32 xy=WORD(entry);
        if (WORD(entry+8u) || WORD(entry+4u)==0x7fffffffu ||
            WORD(table+0x1f4u+i*0x254u)!=xy) continue;
        if (xy==cell) return (int)i;
        /* Never search a body box for a substitute eye. A neighboring
         * sample must be centered inside both the head and the active ROI. */
        if (!size || (xy&65535u)>=HALF(limit) || (xy>>16)>=HALF(limit+2u)) continue;
        u32 cx=HALF(origin)+(xy&65535u)*dx+dx/2u;
        u32 cy=HALF(origin+2u)+(xy>>16)*dy+dy/2u;
        if (cx<HALF(MEAS+0x6cu) || cx>=HALF(MEAS+0x70u) ||
            cy<HALF(MEAS+0x6eu) || cy>=HALF(MEAS+0x72u)) continue;
        u32 ex=cx>x ? cx-x : x-cx,ey=cy>y ? cy-y : y-cy;
        if (2u*ex>=(size&65535u) || 2u*ey>=(size>>16)) continue;
        u32 cost=ex*ex+ey*ey;
        if (cost<best) { best=cost; nearest=(int)i; }
    }
    return nearest;
}

/* Nikon has selected a general wide-area point. Keep native subjects, other
 * AF modes, failed measurements, and the second stream entirely stock. */
static void bird_wide_select(u32 table)
{
    if (WORD(CONTEXT+0x1cu)!=WORK || WORD(WORK+0x14u)!=3u || WORD(WORK+0x84u) ||
        WORD(MEAS+0x64u)!=1u || WORD(MEAS+0xa4u)!=CANDIDATE_A ||
        WORD(MEAS+0x6cu)!=WORD(WIDE_RECT) || WORD(MEAS+0x70u)!=WORD(WIDE_RECT+4u)) return;
    u32 count=HALF(table+4u),old=HALF(MEAS+0x60u),grid=WORD(WORK+0x1acu);
    if (grid>=4u || count>MAX_CELLS || old>=count ||
        WORD(MEAS+0x50u)!=WORD(CANDIDATE_A+16u*old) ||
        WORD(MEAS+0x50u)!=WORD(table+0x1f4u+old*0x254u)) return;
    if (__atomic_exchange_n(&wide_point_lock,1,__ATOMIC_ACQUIRE)) return;
    struct bird_wide_point p=wide_point;
    __atomic_store_n(&wide_point_lock,0,__ATOMIC_RELEASE);
    /* The epoch check also verifies bird mode and supported photo AF. */
    if (!p.epoch || z72_subject_af_tick()-p.tick>65u || !z72_subject_af_current(p.epoch) ||
        !(NATIVE(0x1022cfa7u,u32,u32)(0x5au) || NATIVE(0x1022cfa7u,u32,u32)(0x58u))) return;
    int rank=wide_cell(table,grid,count,p.eye,0);
    if (rank<0) rank=wide_cell(table,grid,count,p.center,p.head_size);
    if (rank<0 || (u32)rank==old) return;
    /* Same three fields as the native first-stream selection at 0x1025a898.
     * Keep the current table, stream, quality gates and lens driver intact. */
    u32 cell=CANDIDATE_A+16u*(u32)rank;
    WORD(MEAS+0x50u)=WORD(cell);
    WORD(MEAS+0x54u)=WORD(cell+4u);
    HALF(MEAS+0x60u)=(uint16_t)rank;
}

__attribute__((naked,aligned(4)))
static u32 wide_select_native(u32 block,u32 extra,u32 measurement)
{
    __asm__ volatile(".inst.w 0xe92d4ff0\n ldr.w pc,[pc,#0]\n .word 0x1025ebe1");
}

static u32 wide_select_hook(u32 block,u32 extra,u32 measurement)
{
    if (measurement!=MEAS || !z72_subject_af_active(&bird_detector))
        return wide_select_native(block,extra,measurement);
    u32 owner=WORD(FRAME_OWNERS),frame=WORD(FRAME);
    u32 result=wide_select_native(block,extra,measurement);
    if (!result && owner && owner==WORD(FRAME_OWNERS) && frame==WORD(FRAME) && WORD(owner)==frame) {
        u32 table=WORD(block+8u);
        if (table && table==WORD(AF_GLOBAL+0x10u)) bird_wide_select(table);
    }
    return result;
}

static void bird_wide_prepare(void)
{
    static const struct z72_inline_site site={
        .site=0x1025ebdcu,.original=0x4ff0e92du,.continuation=0x4979460du,.island=0x100ffe58u
    };
    static enum z72_inline_result status;
    if (status==Z72_INLINE_BUSY && z72_host_detect()==Z72_HOST_R5)
        status=z72_inline_entry_install(&site,(u32)wide_select_hook);
}

#undef HALF
#undef WORD
#endif
