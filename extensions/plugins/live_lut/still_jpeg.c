/* SPDX-License-Identifier: MIT */
#include "slave.h"
#include "slave_peer.h"
#include "full_pixels.h"
#include "../../sdk/core/subject_af_slave_task.h"
#include "full_copy.h"

typedef uint32_t u32;
#define WORD(a) (*(volatile u32 *)(a))
#define HALF(a) (*(const volatile unsigned short *)(a))
#define BYTE(a) (*(const volatile unsigned char *)(a))
#define CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))

enum {
    NATIVE_JPEG=0x1012dacdu, STILL_TABLE=0xc18e4000u,
    MAX_WIDTH=8256u, MAX_HEIGHT=5504u, THUMBNAILS=3
};
static const u32 full_jpeg_method[]={0xc1931da0u,0xc1933f9cu};
struct lut_peer z72_jpeg_mailbox;
#define shared z72_jpeg_mailbox

struct jpeg_rows { _Alignas(64) unsigned char data[2*STRIP_ROWS*MAX_WIDTH]; };
static struct jpeg_rows capture_rows;
static u32 processing,table_ready;

struct surface {
    u32 y,uv,pitch_y,pitch_uv,width,height;
    int cached_y,cached_uv;
};

static u32 core_id(void)
{
    u32 value;
    __asm__ volatile("mrc p15,0,%0,c0,c0,5" : "=r"(value));
    return value&255u;
}

static void prepare_table(u32 core)
{
    u32 bit=1u<<(core&31u);
    /* The table was written through the other E6. Invalidate it locally
     * on each core before that core first reads it. */
    if (!(__atomic_load_n(&table_ready,__ATOMIC_ACQUIRE)&bit)) {
        z72_slave_peer_invalidate(shared.table,LUT_TABLE_BYTES);
        __atomic_fetch_or(&table_ready,bit,__ATOMIC_RELEASE);
    }
}

static int ram(u32 address,u32 size)
{
    return !(address&3u) && address>=0xc1000000u && address<=0xc8200000u-size;
}

static int map_plane(u32 address,u32 size)
{
    if ((address&63u) || address<0xc8000000u || address>0xffffffffu-size) return -1;
    int cached=0,uncached=0;
    for (u32 page=address>>20;page<=(address+size-1u)>>20;++page) {
        u32 entry=WORD(STILL_TABLE+page*4u)^(page<<20);
        if (entry!=0x14422u && entry!=0x14426u) return -1;
        cached|=entry==0x14426u;
        uncached|=entry==0x14422u;
    }
    return cached && uncached ? 2 : cached;
}

static int overlap(u32 a,u32 size_a,u32 b,u32 size_b)
{
    return a<b+size_b && b<a+size_a;
}

static int decode(u32 descriptor,struct surface *surface)
{
    if (BYTE(descriptor)!=1 || HALF(descriptor+0xeu) || WORD(descriptor+0x10u)) return 0;
    u32 width=HALF(descriptor+0xau),height=HALF(descriptor+0xcu);
    u32 pitch_y=HALF(descriptor+2u),pitch_uv=HALF(descriptor+4u);
    u32 y=WORD(descriptor+0x14u),uv=WORD(descriptor+0x18u);
    if (!width || width>MAX_WIDTH || (width&1u) || !height || height>MAX_HEIGHT ||
        pitch_y<width || pitch_uv<width || pitch_y>MAX_WIDTH+64u || pitch_uv>MAX_WIDTH+64u)
        return 0;
    u32 y_size=pitch_y*height,uv_size=pitch_uv*height;
    int cached_y=map_plane(y,y_size),cached_uv=map_plane(uv,uv_size);
    /* Cached padding belongs to the same image but cache lines cannot
     * straddle this image and a different writer. */
    if (cached_y<0 || cached_uv<0 || overlap(y,y_size,uv,uv_size) ||
        (cached_y && (pitch_y&31u)) || (cached_uv && (pitch_uv&31u))) return 0;
    *surface=(struct surface){y,uv,pitch_y,pitch_uv,width,height,cached_y,cached_uv};
    return 1;
}

static int disjoint(const struct surface *a,const struct surface *b)
{
    u32 ay=a->pitch_y*a->height,auv=a->pitch_uv*a->height;
    u32 by=b->pitch_y*b->height,buv=b->pitch_uv*b->height;
    return !overlap(a->y,ay,b->y,by) && !overlap(a->y,ay,b->uv,buv) &&
           !overlap(a->uv,auv,b->y,by) && !overlap(a->uv,auv,b->uv,buv);
}

/* The master only touches a private tile. If the worker falls behind, leave
 * its tile alone until acknowledged and finish the actual surface locally. */
static int tile_idle(struct lut_lane *lane)
{
    z72_slave_peer_invalidate(&lane->completed,4);
    return *(volatile u32 *)&lane->completed==lane->job.serial;
}

static void copy_line(unsigned char *dst,const unsigned char *src,u32 bytes)
{
    if(!bytes) return;
    if((((u32)dst|(u32)src|bytes)&31u)==0) {
        full_copy_aligned(dst,src,bytes);
        return;
    }
    if(!(((u32)dst|(u32)src)&3u)) {
        CALL(0x101675b8u,void,void *,const void *,u32)(dst,src,bytes);
        return;
    }
    for(u32 i=0;i<bytes;++i) dst[i]=src[i];
}

#include "jpeg_dma.h"

static int dma_copy_tile(const struct surface *s,u32 first,int commit,unsigned char *tile,u32 rows,int remote)
{
    u32 bytes=rows*s->width;
    if(!dma_ready || dma_disabled || s->width<4096 || s->cached_y || s->cached_uv ||
       s->pitch_y!=s->width || s->pitch_uv!=s->width || bytes<32768 || (bytes&63u))
        return 0;
    u32 y=s->y+first*s->width,uv=s->uv+first*s->width;
    if(!dma_identity(y,bytes) || !dma_identity(uv,bytes) ||
       !dma_identity((u32)tile,2*bytes)) return 0;
    u32 channels[2];
    int count=dma_acquire(channels);
    if(!count) return 0;
    u32 a=(u32)tile,b=a+bytes;
    /* The master cleaned its results before publishing completion.
     * Only a local producer needs to drain dirty lines before writeback. */
    /* Each plane spans whole cache lines. Prepare UV while Y is in
     * flight, then retire Y independently while the UV channel runs. */
    if(!commit || !remote) full_tile_sync(tile,bytes,commit);
    dma_start(channels[0],commit ? y : a,commit ? a : y,bytes);
    if(!commit || !remote) full_tile_sync(tile+bytes,bytes,commit);
    else if(count==1) full_tile_sync(tile+bytes,bytes,0);
    if(count==2)
        dma_start(channels[1],commit ? uv : b,commit ? b : uv,bytes);
    else
        full_copy_aligned((void *)(commit ? uv : b),(const void *)(commit ? b : uv),bytes);

    int ok=dma_finish(channels[0]);
    if(!commit && !remote) full_tile_sync(tile,bytes,0);
    if(count==2) {
        /* Drain UV even after a Y error before the CPU retries the tile. */
        ok&=dma_finish(channels[1]);
        if(!commit && !remote) full_tile_sync(tile+bytes,bytes,0);
    }
    /* DMA writes are already visible to the master. With one channel
     * only the CPU-copied UV plane needs a clean before handoff. */
    if(!commit && remote && count==1) full_tile_sync(tile+bytes,bytes,1);
    if(!ok) {
        dma_disabled=1;
        return 0;
    }
    return 1;
}

static void transfer_tile(const struct surface *s,u32 first,int commit,unsigned char *tile,u32 rows,struct lut_lane *lane)
{
    u32 plane=rows*s->width;
    int moved=dma_copy_tile(s,first,commit,tile,rows,lane!=0);
    if(!moved) {
        if(commit && lane) full_tile_sync(tile,2*plane,0);
        for(u32 i=0;i<rows;++i) {
            unsigned char *row=tile+i*s->width;
            unsigned char *y=(void *)(s->y+(first+i)*s->pitch_y);
            unsigned char *uv=(void *)(s->uv+(first+i)*s->pitch_uv);
            if(s->cached_y) z72_slave_peer_invalidate(y,s->width);
            if(s->cached_uv) z72_slave_peer_invalidate(uv,s->width);
            if(commit) {
                copy_line(y,row,s->width);
                copy_line(uv,row+plane,s->width);
                if(s->cached_y) z72_slave_peer_clean(y,s->width);
                if(s->cached_uv) z72_slave_peer_clean(uv,s->width);
            } else {
                copy_line(row,y,s->width);
                copy_line(row+plane,uv,s->width);
            }
        }
    }
    if(!commit && lane) {
        if(!moved) full_tile_sync(tile,2*plane,1);
        lane->job.width=s->width;
        ++lane->job.serial;
        z72_slave_peer_clean(&lane->job,sizeof(lane->job));
    }
}

static void grade_rows(const struct surface *s,struct jpeg_rows *scratch,u32 first,u32 count)
{
    /* Only the encoder task may write the actual JPEG surface. Keep
     * mixed mappings and partial cache lines on the scratch path. */
    if(s->cached_y==1 && s->cached_uv==1 && !(s->width&31u)) {
        for(u32 i=first;i<first+count;++i) {
            unsigned char *y=(void *)(s->y+i*s->pitch_y);
            unsigned char *uv=(void *)(s->uv+i*s->pitch_uv);
            z72_slave_peer_invalidate(y,s->width);
            z72_slave_peer_invalidate(uv,s->width);
            full_row(y,uv,s->width,shared.table);
            z72_slave_peer_clean(y,s->width);
            z72_slave_peer_clean(uv,s->width);
        }
        return;
    }
    while(count) {
        u32 rows=count<STRIP_ROWS ? count : STRIP_ROWS;
        transfer_tile(s,first,0,scratch->data,rows,0);
        full_strip(scratch->data,s->width,rows,shared.table);
        transfer_tile(s,first,1,scratch->data,rows,0);
        first+=rows;
        count-=rows;
    }
    __asm__ volatile("dsb sy" ::: "memory");
}

/* As in Bird AF, use the other A7 on the slave. Only the JPEG caller
 * writes camera memory. A late helper can finish on its own scratch copy. */
enum { HELPER_ROWS=32, IDLE=0, QUEUED, WORKING };
struct helper_slot {
    u32 width;
    _Alignas(64) unsigned char tile[2*HELPER_ROWS*FULL_WIDTH];
};
static struct helper_slot helpers[2];
static u32 helper_core;
static int helper_id;

static void assist_rows(void)
{
    u32 next=0;
    for(;;) {
        if(CALL(0x1003edd0u,int,int)(-1)<0) {
            CALL(0x10036009u,int,u32)(5u);
            continue;
        }
        /* Consume one wake per tile. Prefer the other buffer so a freshly
         * refilled slot cannot starve the one already waiting. */
        for(u32 n=0;n<2;++n) {
            u32 index=next^n;
            struct helper_slot *slot=&helpers[index];
            u32 state=QUEUED;
            if(!__atomic_compare_exchange_n(&shared.helper[slot-helpers].value,&state,WORKING,0,
                                             __ATOMIC_ACQUIRE,__ATOMIC_RELAXED)) continue;
            prepare_table(core_id());
            full_strip(slot->tile,slot->width,HELPER_ROWS,shared.table);
            __atomic_store_n(&shared.helper[slot-helpers].value,IDLE,__ATOMIC_RELEASE);
            z72_slave_peer_clean(&shared.helper[index],4);
            next=index^1u;
            break;
        }
    }
}

static void start_helper(u32 core)
{
    static const struct z72_af_slave_task tasks[]={
        Z72_AF_SLAVE_TASK(assist_rows,1),Z72_AF_SLAVE_TASK(assist_rows,2)
    };
    if(core>1) return;
    helper_core=core^1u;
    int id=CALL(0x1003bc3cu,int,const void *)(&tasks[helper_core]);
    if(id>0 && CALL(0x1003c2f0u,int,int,u32)(id,0)>=0) {
        helper_id=id;
    }
}

static int start_local_tile(const struct surface *s,u32 split,struct helper_slot *slot)
{
    if(!helper_id || core_id()==helper_core ||
       __atomic_load_n(&shared.helper[slot-helpers].value,__ATOMIC_ACQUIRE)!=IDLE) return 0;
    transfer_tile(s,split,0,slot->tile,HELPER_ROWS,0);
    slot->width=s->width;
    __atomic_store_n(&shared.helper[slot-helpers].value,QUEUED,__ATOMIC_RELEASE);
    if(CALL(0x1003f000u,int,int)(helper_id)<0) {
        u32 state=QUEUED;
        __atomic_compare_exchange_n(&shared.helper[slot-helpers].value,&state,IDLE,0,__ATOMIC_ACQ_REL,__ATOMIC_RELAXED);
        helper_id=0;
        return 0;
    }
    return 1;
}

static void grade_parallel(const struct surface *s)
{
    /* 16 pairs of planes keep each shared transfer a multiple of 32 bytes.
     * Individual rows only require word alignment, including 1620 px. */
    if((s->width&3u) || s->height<2*HELPER_ROWS) {
        grade_rows(s,&capture_rows,0,s->height);
        return;
    }
    /* Reserve copies from the bottom, consume local strips from the top.
     * Each worker gets another tile immediately on returning its last one. */
    u32 first=0,end=s->height;
    u32 pending[2]={0,0},local[2]={0,0};
    for(;;) {
        int dispatched=0;
        for(u32 i=0;i<2;++i) {
            struct helper_slot *slot=&helpers[i];
            if(local[i] && __atomic_load_n(&shared.helper[slot-helpers].value,__ATOMIC_ACQUIRE)==IDLE) {
                transfer_tile(s,local[i],1,slot->tile,HELPER_ROWS,0);
                local[i]=0;
            }
            /* Leave more work in front of the queued second tile so the
             * worker can finish both before the encoder reaches the tail. */
            u32 reserve=local[i^1u] ? 4*HELPER_ROWS : 2*HELPER_ROWS;
            if(!local[i] && end-first>=reserve && start_local_tile(s,end-HELPER_ROWS,slot)) {
                end-=HELPER_ROWS;
                local[i]=end;
                dispatched=1;
            }
        }
        for(u32 i=0;i<2;++i) {
            struct lut_lane *lane=&shared.lanes[i];
            if(!(shared.control.workers&(1u<<i)) || !tile_idle(lane)) continue;
            if(pending[i]) {
                transfer_tile(s,pending[i],1,lane->tile,FULL_ROWS,lane);
                pending[i]=0;
            }
            if(end-first>=3*FULL_ROWS) {
                end-=FULL_ROWS;
                pending[i]=end;
                transfer_tile(s,end,0,lane->tile,FULL_ROWS,lane);
                dispatched=1;
            }
        }
        /* Every dispatch consumes at least one reserved tile. Recheck
         * completions after the copies, but never spin on a busy worker. */
        if(dispatched) continue;
        if(end-first<STRIP_ROWS) break;
        grade_rows(s,&capture_rows,first,STRIP_ROWS);
        first+=STRIP_ROWS;
    }
    for(u32 i=0;i<2;++i) {
        if(!local[i]) continue;
        struct helper_slot *slot=&helpers[i];
        if(__atomic_load_n(&shared.helper[slot-helpers].value,__ATOMIC_ACQUIRE)==IDLE) {
            transfer_tile(s,local[i],1,slot->tile,HELPER_ROWS,0);
        } else {
            grade_rows(s,&capture_rows,local[i],HELPER_ROWS);
        }
    }
    /* A late lane owns only its copy. Its original rows may be separated
     * by already committed tiles, so finish each interval independently. */
    for(u32 i=0;i<2;++i)
        if(pending[i]) grade_rows(s,&capture_rows,pending[i],FULL_ROWS);
    grade_rows(s,&capture_rows,first,end-first);
}

static enum lut_jpeg_gate grade_capture(u32 request)
{
    if (!ram(request,0x10)) return LUT_JPEG_CONTEXT;
    u32 context=WORD(request+0xcu);
    if (!ram(context,0x4f8)) return LUT_JPEG_CONTEXT;
    u32 output=WORD(context+0x41cu),settings=WORD(context+0x4f4u);
    if (!ram(output,0x48) || !ram(settings,0x2c08)) return LUT_JPEG_OUTPUT;
    if (WORD(output+8u)) return LUT_JPEG_ALREADY_SUBMITTED;
    if (!CALL(0x10135ac1u,int,u32)(settings+0x200u)) return LUT_JPEG_MODE;
    u32 image=WORD(context+0x408u),small=WORD(context+0x418u);
    struct surface surfaces[1u+THUMBNAILS];
    if (!ram(image,0x34) || !decode(image+0x18u,&surfaces[0])) {
        return LUT_JPEG_SURFACE;
    }
    u32 count=1;
    if (ram(small,0x68)) {
        static const unsigned char descriptions[]={0x14,0x30,0x4c};
        for (u32 index=0;index<THUMBNAILS;++index) {
            if (WORD(small+8u+4u*index)!=1 ||
                !decode(small+descriptions[index],&surfaces[count]) ||
                surfaces[count].width>1920u || surfaces[count].height>1280u) continue;
            u32 previous=0;
            while (previous<count && disjoint(&surfaces[previous],&surfaces[count])) ++previous;
            if (previous==count) ++count;
        }
    }
    shared.busy=LUT_GRADING;
    z72_slave_peer_clean(&shared.busy,4);
    u32 core=core_id();
    static u32 generation;
    if(generation!=shared.control.generation) {
        table_ready=0;
        prepare_table(core);
        full_expand(shared.table);
        if(!generation) start_helper(core);
        generation=shared.control.generation;
    } else prepare_table(core);
    dma_check();
    grade_parallel(&surfaces[0]);
    for (u32 index=1;index<count;++index) {
        grade_parallel(&surfaces[index]);
    }
    return LUT_JPEG_GRADED;
}

static u32 jpeg(u32 request,u32 a,u32 b,u32 c)
{
    if(!__atomic_exchange_n(&processing,1,__ATOMIC_ACQUIRE)) {
        /* Announce before reading enabled. The master disables new work
         * and checks all consumers before replacing either table. */
        shared.busy=LUT_CHECKING;
        z72_slave_peer_clean(&shared.busy,4);
        z72_slave_peer_invalidate(&shared.control,sizeof(shared.control));
        if(shared.control.enabled) grade_capture(request);
        z72_slave_peer_clean(shared.helper,sizeof(shared.helper));
        shared.busy=LUT_IDLE;
        z72_slave_peer_clean(&shared.busy,4);
        __atomic_store_n(&processing,0,__ATOMIC_RELEASE);
    }
    return CALL(NATIVE_JPEG,u32,u32,u32,u32,u32)(request,a,b,c);
}

void z72_jpeg_start(void)
{
    if(WORD(0x1012daccu)!=0x41f0e92du || WORD(0x1012dad0u)!=0x68c4b0b2u) return;
    for (u32 i=0;i<sizeof(full_jpeg_method)/sizeof(*full_jpeg_method);++i) {
        u32 slot=full_jpeg_method[i];
        if (WORD(slot-8u)!=1 || WORD(slot-4u) || WORD(slot)!=NATIVE_JPEG ||
            WORD(slot+12u)!=0x1012dc21u) return;
    }
    z72_slave_peer_clean(&shared,sizeof(shared));
    for (u32 i=0;i<sizeof(full_jpeg_method)/sizeof(*full_jpeg_method);++i) {
        u32 slot=full_jpeg_method[i];
        __atomic_store_n((u32 *)slot,(u32)jpeg,__ATOMIC_RELEASE);
        z72_slave_peer_clean((const void *)slot,4);
    }
    shared.ready=1;
    z72_slave_peer_clean(&shared.ready,4);
}
