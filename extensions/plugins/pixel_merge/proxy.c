/* SPDX-License-Identifier: MIT */
#include "proxy.h"
#include "link.h"
#include "pixel_merge.h"
#include "card_read.h"
#include "card_slots.h"
#include "dcf_jpeg.h"
#include "nef_file.h"
#include "photo_capture_hooks.h"
#include "photo_capture_state.h"
#include "slave_peer.h"
#include "work_buffer.h"
#ifdef Z72_PIXEL_MERGE_PEER
#include "diagnostics.h"
#endif

typedef z72_u32 u32;

enum {
    PROXY_WIDTH=1620, PROXY_HEIGHT=1080, PROXY_SMALL_WIDTH=1080, PROXY_SMALL_HEIGHT=720,
    /* Encoded bytes of the main image and of the 1620x1080 preview. */
    PROXY_LIMIT=2u<<20, PROXY_SMALL_LIMIT=1u<<20,
    PROXY_ROW_MAX=2*NX_IMAGE_WIDTH*6, PROXY_ROW_SLACK=64,
    PROXY_DC_WIDTH=NX_IMAGE_WIDTH/8, PROXY_DC_HEIGHT=NX_IMAGE_HEIGHT/8,
    PROXY_CHUNK=65536, PROXY_FAST_BITS=9
};
enum { PROXY_NONE, PROXY_CANCELLED, PROXY_MEMORY, PROXY_READ, PROXY_FORMAT, PROXY_WRITER,
       PROXY_IDENTIFY, PROXY_LINK, PROXY_LINKED };
static u32 proxy_stage,proxy_ms;
static struct dcf_jpeg_state proxy_state;
static unsigned char *proxy_transfer;
static int (*proxy_stop)(void);

static void proxy_result(u32 stage)
{
    __atomic_store_n(&proxy_stage,stage,__ATOMIC_RELAXED);
}

/* No integer divide instruction on the Cortex-A9. The quotient is below 1<<17. */
static unsigned proxy_ratio(unsigned numerator,unsigned denominator)
{
    unsigned quotient=0;
    for (unsigned bit=1u<<16;bit;bit>>=1) {
        unsigned trial=quotient|bit;
        if (trial*denominator<=numerator) quotient=trial;
    }
    return quotient;
}

static int proxy_stopped(void) { return z72_photo_powering_off() || proxy_stop(); }

/* ---- uncompressed outputs: one source row per proxy row, averaged across the columns ---- */

struct proxy_rows {
    unsigned short line[PROXY_WIDTH*3];
    unsigned short edge[PROXY_WIDTH+1];
    _Alignas(64) unsigned char data[PROXY_ROW_MAX+PROXY_ROW_SLACK];
};

static inline unsigned proxy_packed(const unsigned char *row,unsigned index)
{
    const unsigned bit=14u*index;
    const unsigned char *p=row+(bit>>3);
    return ((p[0]|(unsigned)p[1]<<8|(unsigned)p[2]<<16)>>(bit&7u))&0x3fffu;
}

/* Average the source columns of each proxy column and convert to sRGB bytes. */
static void proxy_row(struct proxy_rows *rows,const struct merge_picture *picture,
                      unsigned width,unsigned char *out)
{
    const unsigned format=picture->format;
    const unsigned base=rows->edge[1];
    /* Cells are `base` or base+1 columns wide. */
    const unsigned whole=proxy_ratio(65536u,base),more=proxy_ratio(65536u,base+1);
    for (unsigned x=0;x<width;++x) {
        unsigned first=rows->edge[x],end=rows->edge[x+1],sum[3]={0,0,0};
        for (unsigned at=first;at<end;++at) {
            if (format==MERGE_NEFX) {
                for (unsigned c=0;c<3;++c) sum[c]+=proxy_packed(rows->data,3*at+c);
            } else {
                const unsigned char *p=rows->data+6*at;
                for (unsigned c=0;c<3;++c) sum[c]+=nx_u16(p+2*c);
            }
        }
        const unsigned scale=end-first>base ? more : whole;
        unsigned value[3];
        for (unsigned c=0;c<3;++c) value[c]=(sum[c]*scale)>>16;
        unsigned short *line=rows->line+3*x;
        if (format==MERGE_TIFF) {
            for (unsigned c=0;c<3;++c) line[c]=(unsigned short)value[c];
        } else {
            /* 14 bits per channel with the green doubled. The DNG samples have 16 bits. */
            const unsigned shift=format==MERGE_NEFX ? 0u : 2u;
            line[0]=(unsigned short)(value[0]>>shift);
            line[1]=(unsigned short)((value[1]>>shift)<<1);
            line[2]=(unsigned short)(value[2]>>shift);
        }
    }
    if (format!=MERGE_TIFF) merge_picture_render(rows->line,width);
    for (unsigned i=0;i<3*width;++i) out[i]=(unsigned char)(rows->line[i]>>8);
}

static u32 proxy_sample(const struct merge_picture *picture,unsigned char *image,
                        unsigned width,unsigned height)
{
    const unsigned stride=picture->format==MERGE_NEFX ? (picture->width*21u)>>2 : picture->width*6u;
    if (stride>PROXY_ROW_MAX || picture->width<width || picture->height<height) return PROXY_FORMAT;
    struct z72_buffer storage={0};
    if (!z72_buffer_acquire(&storage,sizeof(struct proxy_rows),Z72_LOCAL_ONLY)) return PROXY_MEMORY;
    struct proxy_rows *rows=(void *)storage.data;
    for (unsigned x=0,at=0,rest=0;x<=width;++x) {
        rows->edge[x]=(unsigned short)at;
        for (rest+=picture->width;rest>=width;rest-=width) ++at;
    }
    u32 file[10],status=PROXY_READ;
    if (card_open(file,picture->path)) {
        status=0;
        /* The centre of each proxy row: (2y+1)*height/(2*rows), without dividing. */
        unsigned source=0,rest=picture->height;
        const unsigned step=2*height;
        for (unsigned y=0;y<height && !status;++y,rest+=2*picture->height) {
            while (rest>=step) { rest-=step; ++source; }
            if (!(y&31u) && proxy_stopped()) status=PROXY_CANCELLED;
            else if (file[7] || !nx_read(file,picture->data+source*stride,rows->data,stride))
                status=PROXY_READ;
            else proxy_row(rows,picture,width,image+3*width*y);
        }
        if (!card_close(file) && !status) status=PROXY_READ;
    }
    z72_buffer_release(&storage);
    return status;
}

/* ---- JPEG output: the DC terms of the module's own baseline 4:2:0 stream ---- */

struct proxy_huffman {
    unsigned short fast[1u<<PROXY_FAST_BITS];    /* length<<8 | symbol, 0: longer code */
    unsigned maximum[17];                        /* first code above each length */
    int index[17];                               /* symbol index minus code, per length */
    unsigned char symbols[256];
};

struct proxy_jpeg {
    _Alignas(64) unsigned char chunk[PROXY_CHUNK];
    unsigned char image[PROXY_DC_WIDTH*PROXY_DC_HEIGHT*3];
    struct proxy_huffman table[2][2];            /* [class][id] */
    u32 *file;
    unsigned left,at,count,bits,available,failed,ended;
    unsigned quant[4];
};

static unsigned proxy_byte(struct proxy_jpeg *jpeg)
{
    if (jpeg->at==jpeg->count) {
        unsigned bytes=jpeg->left<PROXY_CHUNK ? jpeg->left : PROXY_CHUNK;
        if (!bytes || !nx_read_current(jpeg->file,jpeg->chunk,bytes)) {
            jpeg->failed=1;
            return 0;
        }
        jpeg->left-=bytes;
        jpeg->count=bytes;
        jpeg->at=0;
    }
    return jpeg->chunk[jpeg->at++];
}

/* At least 16 bits in the buffer. Past a marker the stream reads as ones. */
static inline void proxy_fill(struct proxy_jpeg *jpeg)
{
    while (jpeg->available<=24) {
        unsigned byte=0xff;
        if (!jpeg->ended) {
            byte=proxy_byte(jpeg);
            if (byte==0xff && proxy_byte(jpeg)) jpeg->ended=1;
        }
        jpeg->bits|=byte<<(24-jpeg->available);
        jpeg->available+=8;
    }
}

static inline void proxy_drop(struct proxy_jpeg *jpeg,unsigned length)
{
    jpeg->bits<<=length;
    jpeg->available-=length;
}

static unsigned proxy_symbol(struct proxy_jpeg *jpeg,const struct proxy_huffman *table)
{
    proxy_fill(jpeg);
    unsigned entry=table->fast[jpeg->bits>>(32-PROXY_FAST_BITS)];
    if (entry) {
        proxy_drop(jpeg,entry>>8);
        return entry&255u;
    }
    for (unsigned length=PROXY_FAST_BITS+1;length<=16;++length) {
        unsigned code=jpeg->bits>>(32-length);
        if (code<table->maximum[length]) {
            proxy_drop(jpeg,length);
            return table->symbols[(unsigned)(table->index[length]+(int)code)&255u];
        }
    }
    jpeg->failed=1;
    return 0;
}

static int proxy_table(struct proxy_huffman *table,const unsigned char *counts,
                       const unsigned char *symbols,unsigned total)
{
    for (unsigned i=0;i<(1u<<PROXY_FAST_BITS);++i) table->fast[i]=0;
    for (unsigned i=0;i<total;++i) table->symbols[i]=symbols[i];
    unsigned code=0,index=0;
    for (unsigned length=1;length<=16;++length,code<<=1) {
        table->index[length]=(int)index-(int)code;
        for (unsigned i=0;i<counts[length-1];++i,++code,++index) {
            if (index>=total || code>=(1u<<length)) return 0;
            if (length<=PROXY_FAST_BITS) {
                unsigned first=code<<(PROXY_FAST_BITS-length),span=1u<<(PROXY_FAST_BITS-length);
                for (unsigned k=0;k<span;++k)
                    table->fast[first+k]=(unsigned short)(length<<8|symbols[index]);
            }
        }
        table->maximum[length]=code;
    }
    return index==total;
}

/* One 8x8 block: returns the DC difference, skips the rest. */
static int proxy_block(struct proxy_jpeg *jpeg,unsigned id)
{
    unsigned length=proxy_symbol(jpeg,&jpeg->table[0][id]);
    int difference=0;
    if (length>11) jpeg->failed=1;
    else if (length) {
        proxy_fill(jpeg);
        unsigned value=jpeg->bits>>(32-length);
        proxy_drop(jpeg,length);
        difference=value<(1u<<(length-1)) ? (int)value-(int)(1u<<length)+1 : (int)value;
    }
    for (unsigned k=1;k<64 && !jpeg->failed;++k) {
        unsigned symbol=proxy_symbol(jpeg,&jpeg->table[1][id]);
        unsigned size=symbol&15u;
        if (size) {
            k+=symbol>>4;
            proxy_fill(jpeg);
            proxy_drop(jpeg,size);
        } else if (symbol==0xf0) k+=15;
        else break;
    }
    return difference;
}

static inline unsigned char proxy_clamp(int value)
{
    return (unsigned char)(value<0 ? 0 : value>255 ? 255 : value);
}

static int proxy_marker_header(struct proxy_jpeg *jpeg,const struct merge_picture *picture)
{
    unsigned char segment[256];
    unsigned frame=0;
    if (proxy_byte(jpeg)!=0xff || proxy_byte(jpeg)!=0xd8) return 0;
    for (;;) {
        if (proxy_byte(jpeg)!=0xff) return 0;
        unsigned marker=proxy_byte(jpeg),bytes=proxy_byte(jpeg)<<8;
        bytes|=proxy_byte(jpeg);
        if (jpeg->failed || bytes<2) return 0;
        bytes-=2;
        if (marker==0xe1) {
            while (bytes-- && !jpeg->failed) (void)proxy_byte(jpeg);
            continue;
        }
        if (bytes>sizeof(segment)) return 0;
        for (unsigned i=0;i<bytes;++i) segment[i]=(unsigned char)proxy_byte(jpeg);
        if (jpeg->failed) return 0;
        if (marker==0xdb) {
            if (bytes!=65 || segment[0]>3) return 0;
            jpeg->quant[segment[0]]=segment[1];
        } else if (marker==0xc4) {
            unsigned total=0;
            if (bytes<17 || (segment[0]&0xee)) return 0;
            for (unsigned i=1;i<=16;++i) total+=segment[i];
            if (total!=bytes-17 ||
                !proxy_table(&jpeg->table[segment[0]>>4][segment[0]&1],segment+1,segment+17,total)) return 0;
        } else if (marker==0xc0) {
            static const unsigned char layout[]={3,1,0x22,0,2,0x11,1,3,0x11,1};
            if (bytes!=15 || segment[0]!=8 || !nx_equal(segment+5,layout,sizeof(layout)) ||
                (((unsigned)segment[3]<<8)|segment[4])!=picture->width ||
                (((unsigned)segment[1]<<8)|segment[2])!=picture->height) return 0;
            frame=1;
        } else if (marker==0xda) {
            static const unsigned char scan[]={3,1,0,2,0x11,3,0x11,0,63,0};
            return frame && bytes==sizeof(scan) && nx_equal(segment,scan,sizeof(scan)) &&
                jpeg->quant[0] && jpeg->quant[1];
        } else return 0;
    }
}

/* One pixel per 8x8 luma block at x1 and per 16x16 MCU at x2: PROXY_DC_WIDTH either way. */
static u32 proxy_decode_scan(struct proxy_jpeg *jpeg,const struct merge_picture *picture)
{
    const unsigned scale=picture->width==NX_IMAGE_WIDTH ? 1u : 2u;
    const unsigned columns=picture->width>>4,lines=picture->height>>4;
    int dc[3]={0,0,0};
    for (unsigned my=0;my<lines;++my) {
        if (!(my&7u) && proxy_stopped()) return PROXY_CANCELLED;
        for (unsigned mx=0;mx<columns;++mx) {
            int luma[4],chroma[2],sum=0;
            for (unsigned i=0;i<4;++i) {
                dc[0]+=proxy_block(jpeg,0);
                luma[i]=((dc[0]*(int)jpeg->quant[0]+4)>>3)+128;
                sum+=luma[i];
            }
            for (unsigned c=0;c<2;++c) {
                dc[1+c]+=proxy_block(jpeg,1);
                chroma[c]=(dc[1+c]*(int)jpeg->quant[1]+4)>>3;
            }
            if (jpeg->failed) return PROXY_READ;
            const int r=(359*chroma[1])>>8,g=-((88*chroma[0]+183*chroma[1])>>8),b=(454*chroma[0])>>8;
            const unsigned pixels=scale==1 ? 4u : 1u;
            if (scale==2) luma[0]=(sum+2)>>2;
            for (unsigned i=0;i<pixels;++i) {
                const unsigned x=scale==1 ? 2*mx+(i&1) : mx,y=scale==1 ? 2*my+(i>>1) : my;
                unsigned char *out=jpeg->image+3*(y*PROXY_DC_WIDTH+x);
                out[0]=proxy_clamp(luma[i]+r);
                out[1]=proxy_clamp(luma[i]+g);
                out[2]=proxy_clamp(luma[i]+b);
            }
        }
    }
    return 0;
}

static void proxy_bilinear(const unsigned char *source,unsigned char *image,unsigned width,unsigned height)
{
    /* Source positions in 1/256 of a pixel. */
    const unsigned step_x=proxy_ratio((PROXY_DC_WIDTH-1)<<14,width-1);
    const unsigned step_y=proxy_ratio((PROXY_DC_HEIGHT-1)<<14,height-1);
    for (unsigned y=0;y<height;++y) {
        const unsigned v=(y*step_y)>>6,fy=v&255u;
        const unsigned char *top=source+3*PROXY_DC_WIDTH*(v>>8);
        const unsigned char *bottom=top+((v>>8)+1<PROXY_DC_HEIGHT ? 3*PROXY_DC_WIDTH : 0);
        for (unsigned x=0;x<width;++x) {
            const unsigned h=(x*step_x)>>6,fx=h&255u,left=3*(h>>8);
            const unsigned right=left+((h>>8)+1<PROXY_DC_WIDTH ? 3u : 0u);
            for (unsigned c=0;c<3;++c) {
                unsigned a=top[left+c]*(256-fx)+top[right+c]*fx;
                unsigned b=bottom[left+c]*(256-fx)+bottom[right+c]*fx;
                *image++=(unsigned char)((a*(256-fy)+b*fy+32768)>>16);
            }
        }
    }
}

static u32 proxy_decode(const struct merge_picture *picture,unsigned char *image,
                        unsigned width,unsigned height)
{
    if ((picture->width!=NX_IMAGE_WIDTH && picture->width!=2*NX_IMAGE_WIDTH) ||
        picture->height!=(picture->width==NX_IMAGE_WIDTH ? NX_IMAGE_HEIGHT : 2*NX_IMAGE_HEIGHT))
        return PROXY_FORMAT;
    struct z72_buffer storage={0};
    if (!z72_buffer_acquire(&storage,sizeof(struct proxy_jpeg),Z72_LOCAL_ONLY)) return PROXY_MEMORY;
    struct proxy_jpeg *jpeg=(void *)storage.data;
    u32 file[10],status=PROXY_READ;
    if (card_open(file,picture->path)) {
        jpeg->file=file;
        jpeg->left=file[7] ? 0 : file[6];
        jpeg->at=jpeg->count=jpeg->bits=jpeg->available=jpeg->failed=jpeg->ended=0;
        for (unsigned i=0;i<4;++i) jpeg->quant[i]=0;
        if (proxy_marker_header(jpeg,picture)) status=proxy_decode_scan(jpeg,picture);
        else status=jpeg->failed ? PROXY_READ : PROXY_FORMAT;
        if (!card_close(file) && !status) status=PROXY_READ;
    }
    if (!status) proxy_bilinear(jpeg->image,image,width,height);
    z72_buffer_release(&storage);
    return status;
}

/* The merge has no Picture Control and looks darker than the camera's own JPEG. This curve,
 * for the copy only, is the median from two series shot with Picture Control Neutral. */
static void proxy_tone(unsigned char *image,unsigned bytes)
{
    static const unsigned char knots[17]={0,17,37,59,84,111,136,156,173,191,208,224,236,243,248,252,255};
    unsigned char curve[256];
    for (unsigned i=0;i<256;++i) {
        const unsigned at=i>>4,part=i&15u;
        curve[i]=(unsigned char)((knots[at]*(16-part)+knots[at+1]*part+8)>>4);
    }
    for (unsigned i=0;i<bytes;++i) image[i]=curve[image[i]];
}

/* ---- the word on the picture ---- */

/* A small white MERGED on a black box in the upper left corner, below the line of icons that
 * playback draws there. Upright for orientations 1, 3, 6 and 8. Drawn at the size of each
 * embedded image, so that it can also be read in the 160x120 thumbnail. */
static void proxy_mark(const struct dcf_jpeg *job,unsigned char *rows,u32 stride,u32 first,
                       u32 width,u32 height)
{
    static const unsigned char glyphs[6][7]={
        {0x11,0x1b,0x15,0x15,0x11,0x11,0x11},       /* M */
        {0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f},       /* E */
        {0x1e,0x11,0x11,0x1e,0x14,0x12,0x11},       /* R */
        {0x0e,0x11,0x10,0x17,0x11,0x11,0x0f},       /* G */
        {0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f},       /* E */
        {0x1e,0x11,0x11,0x11,0x11,0x11,0x1e}        /* D */
    };
    /* Pixels per font cell. The box is 39 by 11 cells. */
    const u32 unit=width>=PROXY_WIDTH ? 5u : width>=PROXY_SMALL_WIDTH ? 3u : width>=640 ? 2u : 1u;
    const u32 orientation=*(const u32 *)job->arg;
    const int sideways=orientation==6 || orientation==8;
    const u32 left=8*unit,top=(sideways ? width : height)>>3;
    for (u32 row=0;row<8 && first+row<height;++row) for (u32 sx=0;sx<width;++sx) {
        const u32 sy=first+row;
        u32 x=sx,y=sy;                          /* upright position of the stored pixel */
        if (orientation==3) { x=width-1-sx; y=height-1-sy; }
        else if (orientation==6) { x=height-1-sy; y=sx; }
        else if (orientation==8) { x=sy; y=width-1-sx; }
        if (x<left || x>=left+39*unit || y<top || y>=top+11*unit) continue;
        u32 column=0,line=0,letter=0;
        for (x-=left;x>=unit;x-=unit) ++column;
        for (y-=top;y>=unit;y-=unit) ++line;
        unsigned char value=0;
        if (line>=2 && line<9 && column>=2 && column<37) {
            for (column-=2;column>=6;column-=6) ++letter;
            if (column<5 && (glyphs[letter][line-2]&(16u>>column))) value=255;
        }
        unsigned char *pixel=rows+row*stride+3*sx;
        pixel[0]=pixel[1]=pixel[2]=value;
    }
}

/* ---- saving and linking ---- */

static int proxy_allowed(const struct dcf_jpeg *job,int opening)
{
    return !proxy_stopped() && (!opening || z72_ready_drive((u32)(job->drive-'A'))==job->drive);
}

static const void *proxy_copy(const void *data,u32 bytes)
{
    Z72_CARD_CALL(0x10360facu,void,void *,const void *,u32)(proxy_transfer,data,bytes);
    z72_slave_peer_clean(proxy_transfer,bytes);
    return proxy_transfer;
}

static void proxy_exif(const struct dcf_jpeg *job,unsigned char *header,u32 width,u32 height,
                       const unsigned char stamp[12],u32 thumbnail_bytes)
{
    (void)job;
    merge_picture_exif(header,width,height,stamp,thumbnail_bytes);
}

/* Returns a proxy stage. PROXY_MEMORY and PROXY_WRITER with a full buffer allow a smaller retry. */
static u32 proxy_save_size(const struct merge_picture *picture,unsigned width,unsigned height)
{
    const u32 limit=width==PROXY_WIDTH ? PROXY_LIMIT : PROXY_SMALL_LIMIT;
    struct z72_buffer storage={0},transfer={0};
    if (!z72_buffer_acquire(&storage,width*height*3,Z72_LOCAL_ONLY)) return PROXY_MEMORY;
    u32 status=picture->format==MERGE_JPEG ? proxy_decode(picture,storage.data,width,height) :
        proxy_sample(picture,storage.data,width,height);
    if (!status && !z72_buffer_acquire(&transfer,DCF_JPEG_CHUNK+DCF_JPEG_CONTEXT,Z72_LOCAL_ONLY))
        status=PROXY_MEMORY;
    if (!status) {
        proxy_tone(storage.data,width*height*3);
        proxy_transfer=transfer.data;
        const struct dcf_jpeg job={
            .pixels=storage.data,.width=width,.height=height,.step=3,
            .main_width=width,.main_height=height,
            .main_limit=limit,.preview_limit=limit,
            .drive=picture->path[0],.allowed=proxy_allowed,.exif=proxy_exif,.mark=proxy_mark,.arg=&picture->orientation,
            .stage=proxy_copy,.context=transfer.data+DCF_JPEG_CHUNK,.state=&proxy_state,
        };
        status=dcf_jpeg_save(&job) ? 0 : proxy_stopped() ? PROXY_CANCELLED : PROXY_WRITER;
        /* The native catalogue only: no observer may treat the proxy as a new shot. */
        if (proxy_state.noticed) z72_photo_publish_image_native(DCF_JPEG_EVENT,(u32)proxy_state.notice);
    }
    z72_buffer_release(&transfer);
    z72_buffer_release(&storage);
    return status;
}

static u32 proxy_run(void)
{
    const struct merge_picture *picture=merge_picture_last();
    if (!picture) return PROXY_NONE;
    if (proxy_stopped()) return PROXY_CANCELLED;
    u32 status=proxy_save_size(picture,PROXY_WIDTH,PROXY_HEIGHT);
    if (status==PROXY_MEMORY || (status==PROXY_WRITER &&
            (proxy_state.stage==DCF_JPEG_WORKSPACE || proxy_state.stage==DCF_JPEG_ENCODE)))
        status=proxy_save_size(picture,PROXY_SMALL_WIDTH,PROXY_SMALL_HEIGHT);
    if (status) return status;
    if (z72_photo_powering_off()) return PROXY_CANCELLED;
    struct merge_big_file file;
    if (!merge_big_file_identify(picture->path,&file)) return PROXY_IDENTIFY;
    return merge_link_add(proxy_state.id,&file) ? PROXY_LINKED : PROXY_LINK;
}

void merge_proxy_save(int (*stop_requested)(void))
{
    const u32 start=merge_tick();
    proxy_stop=stop_requested;
    proxy_state=(struct dcf_jpeg_state){0};
    proxy_result(PROXY_NONE);
    proxy_result(proxy_run());
    __atomic_store_n(&proxy_ms,merge_tick()-start,__ATOMIC_RELAXED);
}

#ifdef Z72_PIXEL_MERGE_PEER
void merge_proxy_log(struct z72_diagnostic_log *log)
{
    static const char *const stages[]={"none","cancelled","memory","read","format","writer",
        "identify","link","linked"};
    z72_diagnostics_text(log,"proxy",stages[__atomic_load_n(&proxy_stage,__ATOMIC_RELAXED)]);
    /* Stage of the DCF writer (dcf_jpeg.h) and the status of the call that failed there. */
    z72_diagnostics_u32(log,"proxy_writer",__atomic_load_n(&proxy_state.stage,__ATOMIC_RELAXED));
    z72_diagnostics_u32(log,"proxy_status",__atomic_load_n(&proxy_state.status,__ATOMIC_RELAXED));
    z72_diagnostics_u32(log,"proxy_id",__atomic_load_n(&proxy_state.id,__ATOMIC_RELAXED));
    z72_diagnostics_u32(log,"proxy_ms",__atomic_load_n(&proxy_ms,__ATOMIC_RELAXED));
}
#endif
