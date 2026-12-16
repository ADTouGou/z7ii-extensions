/* SPDX-License-Identifier: MIT */
#ifndef Z72_FULL_PIXELS_H
#define Z72_FULL_PIXELS_H
#include "lut_peer.h"
/* Offset successive columns by one extra cache line to avoid 1 KiB set conflicts. */
static _Alignas(64) uint32_t neutral[CACHE_EDGE*CACHE_EDGE][256+8];

/* Decode one exact YCbCr triplet. Dictionary offsets are bounded by the
 * 12/14/14-bit fields. Deltas wrap independently within each byte. */
static inline uint32_t full_pixel(const uint32_t *table,const uint32_t *column,unsigned y)
{
    const uint32_t *block=column+2*(y>>5);
    uint32_t base=block[0],ids=block[1];
    const unsigned char *patterns=(const unsigned char *)(table+DIRECTORY_WORDS)+(y&31u);
    unsigned iy=(base>>24)|((ids&15u)<<8);
    unsigned ib=Y_PATTERNS+((ids>>4)&16383u);
    unsigned ir=Y_PATTERNS+C_PATTERNS+(ids>>18);
    uint32_t delta=patterns[iy*32]|(patterns[ib*32]<<8)|(patterns[ir*32]<<16);
#if defined(__arm__)
    uint32_t output;
    __asm__("uadd8 %0,%1,%2" : "=r"(output) : "r"(base),"r"(delta));
    return output&0xffffffu;
#else
    return ((base+delta)&0xffu) | (((base&0xff00u)+(delta&0xff00u))&0xff00u)
           | (((base&0xff0000u)+(delta&0xff0000u))&0xff0000u);
#endif
}

/* Direct row pointers remove the per-pair range and stride arithmetic. */
static const uint32_t *fast_column[65536];

static void full_expand(const uint32_t *table)
{
    for(unsigned row=0;row<CACHE_EDGE*CACHE_EDGE;++row) {
        unsigned cb=CACHE_LOW+row%CACHE_EDGE,cr=CACHE_LOW+row/CACHE_EDGE;
        const uint32_t *column=table+COLUMN_WORDS*(cb+256*cr);
        for(unsigned y=0;y<256;++y)
            neutral[row][y]=full_pixel(table,column,y);
        fast_column[cb+256*cr]=neutral[row];
    }
}

/* Scratch rows and master tiles are 64-byte aligned, including both
 * planes for the even-width NV16 pairs. */
typedef uint16_t __attribute__((may_alias)) full_pair;

typedef uint32_t __attribute__((may_alias)) full_word;

static inline uint32_t rounded_uv(uint32_t left,uint32_t right)
{
#if defined(__arm__)
    /* Complemented halving subtract rounds up. Undo the sign bias after
     * packing the two UV pairs into one word. */
    uint32_t value;
    __asm__("uhsub8 %0,%1,%2" : "=r"(value) : "r"(left),"r"(~right));
    return value>>8;
#else
    uint32_t a=left>>8,b=right>>8;
    return (((a&255u)+(b&255u)+1)/2+(((a>>8)+(b>>8)+1)/2)*256)^0x8080u;
#endif
}

static inline void full_one_pair(unsigned char *y,unsigned char *uv,const uint32_t *table)
{
    unsigned chroma=*(const full_pair *)uv;
    const uint32_t *row=fast_column[chroma];
    const uint32_t *column=table+COLUMN_WORDS*chroma;
    uint32_t left=row ? row[y[0]] : full_pixel(table,column,y[0]);
    uint32_t right=row ? row[y[1]] : full_pixel(table,column,y[1]);
    *(full_pair *)y=(left&255u)|(right<<8);
    *(full_pair *)uv=(full_pair)(rounded_uv(left,right)^0x8080u);
}

static inline void full_row(unsigned char *y,unsigned char *uv,unsigned width,const uint32_t *table)
{
    /* Four-byte steps preserve alignment even across dictionary misses. */
    if(!(((uintptr_t)y|(uintptr_t)uv)&3u)) {
        while(width>=4) {
            uint32_t chroma=*(const full_word *)uv;
            const uint32_t *a=fast_column[chroma&65535u];
            const uint32_t *b=fast_column[chroma>>16];
            if(a && b) {
                uint32_t luma=*(const full_word *)y;
                uint32_t p0=a[luma&255u],p2=b[(luma>>16)&255u];
                uint32_t p1=a[(luma>>8)&255u],p3=b[luma>>24];
                uint32_t ab=rounded_uv(p0,p1),cd=rounded_uv(p2,p3);
                *(full_word *)y=(p0&255u)|((p1&255u)<<8)|((p2&255u)<<16)|(p3<<24);
                *(full_word *)uv=((ab&65535u)|(cd<<16))^0x80808080u;
            } else {
                full_one_pair(y,uv,table);
                full_one_pair(y+2,uv+2,table);
            }
            y+=4;
            uv+=4;
            width-=4;
        }
    }
    for(unsigned x=0;x<width;x+=2) full_one_pair(y+x,uv+x,table);
}

/* Keep neighboring rows of the same subject together in the A7 data cache.
 * Planar tiles allow the slave mover to submit Y and UV independently. */
enum { STRIP_ROWS=8, TILE_WIDTH=128 };
static inline void full_strip(unsigned char *data,unsigned width,unsigned rows,const uint32_t *table)
{
    for(unsigned first=0;first<rows;first+=STRIP_ROWS) {
        unsigned end=rows-first<STRIP_ROWS ? rows : first+STRIP_ROWS;
        for(unsigned x=0;x<width;x+=TILE_WIDTH) {
            unsigned n=width-x<TILE_WIDTH ? width-x : TILE_WIDTH;
            for(unsigned i=first;i<end;++i) {
                unsigned char *row=data+i*width+x;
                full_row(row,row+rows*width,n,table);
            }
        }
    }
}
#endif
