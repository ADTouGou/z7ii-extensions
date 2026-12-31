/* SPDX-License-Identifier: MIT */
/* FX H+ on C 1.70-r5 with the mechanical or electronic front-curtain shutter.
 * Only the time between pictures and the processor that takes each one change.
 * Shutter, readout and saving stay stock. */
#include "hplus.h"
#include "features.h"
#include "inline_call.h"

typedef z72_u32 u32;
#define BYTE(a) (*(const volatile unsigned char *)(a))
#define CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))
#define LOAD(x) __atomic_load_n(&(x),__ATOMIC_ACQUIRE)
#define STORE(x,v) __atomic_store_n(&(x),(v),__ATOMIC_RELEASE)

enum {
    MECHANICAL=0, FRONT_CURTAIN=1,      /* 2 is silent photography */
    RATE_12BIT=9, STOCK_MS=100, MECHANICAL_MS=71, FRONT_CURTAIN_MS=77,
    SAME_BURST_US=125000,
    SECOND=0, MAIN=1, MAIN_BUFFERS=0, SECOND_BUFFERS=0x50,
    ROOM=1, ON_SECOND=2, FLAGS=3
};

/* released: when a boosted picture was started. Written by the interval hook.
 * dealt: when a picture got its processor, with the flags above in its low bits.
 * Written by the processor hook. */
static u32 released,dealt,period=STOCK_MS;

static u32 previous(void)
{
    u32 last=LOAD(dealt);
    return micros()-(last&~(u32)FLAGS)<SAME_BURST_US ? last&FLAGS : 0;
}

/* The type chosen for the next picture. Auto is already resolved here. */
static u32 shutter_type(void) { return CALL(0x1026bc61u,u32,void)(); }

/* With the front curtain the sensor is ready again only some time after each
 * readout. On a camera at 1/1000 s pictures came every 74 to 78 ms, however
 * short the interval asked for, and evenly when asked for 78 ms. */
static u32 boost_ms(void)
{
    u32 type=shutter_type();
    return type==MECHANICAL ? MECHANICAL_MS : type==FRONT_CURTAIN ? FRONT_CURTAIN_MS : STOCK_MS;
}

static u32 setting(u32 id) { return CALL(0x1034ffbfu,u32,u32)(id); }

/* 1/320 s or faster, where shutter type Auto also uses the mechanical shutter.
 * Longer exposures start the next picture closer to the readout of this one
 * than any stock setting does. That has not been tested. */
static int short_exposure(void)
{
    struct { short steps,unused; int value; } speed={0,0,0}; /* EV above 1 s, times steps */
    CALL(0x101004cfu,u32,u32,void *,u32)(0x1608,&speed,sizeof(speed));
    return speed.steps>0 && speed.value>0 && speed.value<0x10000 && speed.value*6>=speed.steps*50;
}

/* The stock 10 fps rate covers many more cases than the one that was tested. */
static int supported(void)
{
    return hplus_fx_raw_burst() &&
        setting(0x161a)==1 &&               /* RAW without a JPEG */
        setting(0x1617)==0 &&               /* RAW size L */
        setting(0x1669)==1 &&               /* Single-point AF or MF, so no subject detection */
        setting(0x1e01)==0 &&               /* no flash */
        shutter_type()<=FRONT_CURTAIN &&
        short_exposure() &&
        !BYTE(0xb23f7e84u) &&               /* no bracketing or multiple exposure */
        !CALL(0x10350d87u,u32,u32)(0xe2a0); /* no interval timer, time-lapse or focus shift */
}

/* The release task asks twice just before it starts a picture. The answer is
 * the time to the next one. Two requests within 75 ms after the start only
 * describe that picture. */
u32 mechanical_hplus_interval(u32 caller,u32 rate,u32 depth,u32 stock)
{
    if (rate!=RATE_12BIT || stock!=STOCK_MS || depth) return stock;
    if (caller==0x1022b576u) {
        u32 now=micros(),boost=mechanical_hplus_enabled() && supported();
        STORE(released,boost ? now|1u : 0);
        STORE(period,boost && (previous()&ROOM) ? boost_ms() : STOCK_MS);
    } else if (caller==0x1031f0beu || caller==0x10398e60u) {
        u32 start=LOAD(released);
        if (!start || micros()-start>=SAME_BURST_US) return stock;
    } else if (caller!=0x1022b59cu) return stock;
    return LOAD(period);
}

/* The stock order of seven gives the second processor two pictures in a row.
 * It needs about 78 ms for each, so at 71 or 77 ms the next readout stalls and can
 * damage the picture. Take turns instead. The caller still picks the other side
 * if this one has fewer than two free buffers, which could again make it two in
 * a row. Go back to the stock interval while there is still room on both sides. */
__attribute__((used,noinline)) static u32 take_turns(u32 counter,u32 bytes)
{
    u32 now=micros(),start=LOAD(released),last=previous();
    u32 boost=start && now-start<SAME_BURST_US;
    u32 side=boost ? !(counter&1u) : CALL(0x103aea0fu,u32,u32)(counter);
    if (last&ON_SECOND) side=MAIN;      /* also when the boost ends within a burst */
    if (!boost) {
        STORE(dealt,0);
        return side;
    }
    u32 main=CALL(0x1030daf5u,u32,u32,u32)(MAIN_BUFFERS,bytes);
    u32 second=CALL(0x1030daf5u,u32,u32,u32)(SECOND_BUFFERS,bytes);
    u32 flags=main>=4 && second>=3 ? ROOM : 0;
    if (side==SECOND || main<2) flags|=ON_SECOND;
    STORE(dealt,(now&~(u32)FLAGS)|flags);
    return side;
}

/* r0 is the picture counter, r6 the size of one RAW buffer. */
__attribute__((naked)) static u32 take_turns_entry(void)
{
    __asm__ volatile("mov r1,r6\n b.w take_turns");
}

static const struct z72_inline_site order={
    .site=0x103d1eccu,.original=0xfd9ff7dcu,.continuation=0x46310004u,.island=0x100ffa80u
};

/* Publish the order before the shorter interval. */
int mechanical_hplus_install(void)
{
    static u32 installed;
    if (!installed && z72_inline_call_install(&order,(u32)take_turns_entry)!=Z72_INLINE_READY) return 0;
    installed=1;
    return hplus_interval_install();
}
