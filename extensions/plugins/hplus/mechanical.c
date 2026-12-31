/* SPDX-License-Identifier: MIT */
/* FX H+ on C 1.70-r5 with the mechanical or electronic front-curtain shutter.
 * Only the time between pictures and the processor that takes each one change.
 * Shutter, readout and saving stay stock. */
#include "hplus.h"
#include "features.h"

typedef z72_u32 u32;
#define BYTE(a) (*(const volatile unsigned char *)(a))
#define CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))
#define LOAD(x) __atomic_load_n(&(x),__ATOMIC_ACQUIRE)
#define STORE(x,v) __atomic_store_n(&(x),(v),__ATOMIC_RELEASE)

enum {
    MECHANICAL=0, FRONT_CURTAIN=1,      /* 2 is silent photography */
    RATE_12BIT=9, STOCK_MS=100,
    RATE_AFC_AREA=8, STOCK_AFC_AREA_MS=111,     /* AF-C in any area but Single-point */
    MECHANICAL_MS=71, FRONT_CURTAIN_MS=77
};

static u32 period=STOCK_MS;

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

/* The stock rates cover many more cases than the ones that were tested. */
static int supported(void)
{
    return hplus_fx_raw_burst() &&
        setting(0x161a)==1 &&               /* RAW without a JPEG */
        setting(0x1617)==0 &&               /* RAW size L */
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
    if (depth || !((rate==RATE_12BIT && stock==STOCK_MS) ||
                   (rate==RATE_AFC_AREA && stock==STOCK_AFC_AREA_MS))) return stock;
    if (caller==0x1022b576u) {
        u32 boost=hplus_enabled() && supported();
        if (boost) hplus_burst_asked();
        hplus_turns(boost,0);
        STORE(period,boost && hplus_room() ? boost_ms() : stock);
    } else if (caller==0x1031f0beu || caller==0x10398e60u) {
        if (!hplus_boosted()) return stock;
    } else if (caller!=0x1022b59cu) return stock;
    return LOAD(period);
}

