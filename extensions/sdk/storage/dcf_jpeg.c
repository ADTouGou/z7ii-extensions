/* SPDX-License-Identifier: MIT
 * JPEG/MPF encoding adapted from tylermcm's Z 7 II screenshot PR #13.
 * Reuses the pixel merge JPEG encoder and the native photo file lifecycle. */
#include "dcf_jpeg.h"
#include "card_read.h"
#include "dcim_catalog.h"
#include "nef_file.h"
#include "photo_capture_hooks.h"
#include "work_buffer.h"

typedef z72_u32 u32;
#define CALL Z72_CARD_CALL
enum { MERGE_WIDTH=720, MERGE_HEIGHT=480, MERGE_HEADER_BYTES=DCF_JPEG_HEADER,
       MERGE_OUTPUT_ERROR=1, MERGE_CANCELLED=2 };
enum { THUMB_LIMIT=32768, SMALL_LIMIT=262144, MPF_BYTES=128, JPEG_MAX_WIDTH=3840,
       EXIF_PREFIX=12+MERGE_HEADER_BYTES, PHOTO_DATE_OFFSET=0x2864 };
enum { FILE_MISSING=0x043a0084u, DCF_WAIT_MS=10000, DCF_WAIT_STEP=25 };
enum { NOTICE_EMPTY, NOTICE_COPYING, NOTICE_READY };
static u32 busy,notice_id,notice_state,notice_payload[5];

struct merge_metadata {
    const struct dcf_jpeg *job;
    unsigned char date[12];
    u32 thumbnail_bytes;
};

/* The caller's worker owns this encoder and the output buffer until finish (busy). */
static struct {
    unsigned char *data;
    u32 used,capacity;
} stream;

static int jpeg_result(const struct dcf_jpeg *job,u32 stage,u32 status)
{
    __atomic_store_n(&job->state->status,status,__ATOMIC_RELAXED);
    __atomic_store_n(&job->state->stage,stage,__ATOMIC_RELAXED);
    return stage==DCF_JPEG_READY;
}

static unsigned merge_ratio(unsigned numerator,unsigned denominator)
{
    unsigned quotient=0;
    for (unsigned bit=1u<<16;bit;bit>>=1) {
        unsigned trial=quotient|bit;
        if (trial*denominator<=numerator) quotient=trial;
    }
    return quotient;
}
static unsigned merge_abs(int value) { return value<0 ? (unsigned)-value : (unsigned)value; }
static inline u32 merge_tick(void) { return CALL(0x1062e59du,u32,void)(); }
static int merge_write(int file,const void *data,unsigned bytes)
{
    (void)file;
    if (bytes>stream.capacity-stream.used) return 0;
    const unsigned char *source=data;
    for (u32 i=0;i<bytes;++i) stream.data[stream.used+i]=source[i];
    stream.used+=bytes;
    return 1;
}

static void merge_jpeg_exif(unsigned char *header,unsigned width,unsigned height,
                            unsigned orientation,const struct merge_metadata *metadata)
{
    (void)orientation;
    metadata->job->exif(metadata->job,header,width,height,metadata->date,metadata->thumbnail_bytes);
}
#include "../../plugins/pixel_merge/jpeg.h"

/* DCF thumbnails require 4:2:2: two Y blocks and one each of Cb/Cr per 16x8 MCU.
 * Reuse the merge encoder's DCT, quantization, Huffman and byte-stuffing code. */
static void dcf_mcu422(struct merge_jpeg *jpeg,const unsigned char *start,unsigned stride)
{
    short blocks[4][64];
    for (unsigned y=0;y<8;++y) for (unsigned x=0;x<8;++x) {
        const unsigned char *p=start+y*stride+6*x;
        unsigned block=x>>2,index=8*y+2*(x&3);
        blocks[block][index]=merge_jpeg_luma(p);blocks[block][index+1]=merge_jpeg_luma(p+3);
        int r=p[0]+p[3],g=p[1]+p[4],b=p[2]+p[5];
        blocks[2][8*y+x]=(short)((-43*r-85*g+128*b+255)>>9);
        blocks[3][8*y+x]=(short)((128*r-107*g-21*b+255)>>9);
    }
    merge_jpeg_block(jpeg,blocks[0],0);merge_jpeg_block(jpeg,blocks[1],0);
    merge_jpeg_block(jpeg,blocks[2],1);merge_jpeg_block(jpeg,blocks[3],2);
}

/* One allocation: this struct, then main, thumb, small, preview and MPF. */
struct jpeg_workspace {
    _Alignas(64) unsigned char encoder[sizeof(struct merge_jpeg)+3*8*JPEG_MAX_WIDTH];
    unsigned short columns[JPEG_MAX_WIDTH];
    unsigned char data[];
};

static u32 dcf_encode(struct jpeg_workspace *work,const struct dcf_jpeg *job,
                      const struct merge_metadata *metadata,u32 width,u32 height,
                      unsigned char *out,u32 capacity)
{
    struct merge_jpeg *jpeg=(void *)work->encoder;
    unsigned stride=(width+15)&~15u;
    unsigned fit_width=width,fit_height=merge_ratio(job->height*width,job->width);
    if (fit_height>height) { fit_height=height;fit_width=merge_ratio(job->width*height,job->height); }
    if (!fit_width || !fit_height || stride>JPEG_MAX_WIDTH) return 0;
    unsigned left=(width-fit_width)/2,top=(height-fit_height)/2;
    for (unsigned x=0;x<stride;++x) {
        unsigned dx=x<width ? x : width-1;
        work->columns[x]=dx<left || dx>=left+fit_width ? 0xffffu :
            merge_ratio((dx-left)*job->width,fit_width);
    }
    stream.data=out;
    stream.used=0;
    stream.capacity=capacity;
    merge_jpeg_header_sampling(jpeg,width,height,1,metadata,1);
    for (unsigned y=0;y<height;y+=8) {
        if (!job->allowed(job,0)) return 0;
        for (unsigned dy=0;dy<8;++dy) {
            unsigned yy=y+dy<height ? y+dy : height-1;
            unsigned sy=yy<top || yy>=top+fit_height ? 0xffffu :
                merge_ratio((yy-top)*job->height,fit_height);
            for (unsigned x=0;x<stride;++x) {
                unsigned char *dest=jpeg->rgb+3*(dy*stride+x);
                unsigned sx=work->columns[x];
                if (sy==0xffffu || sx==0xffffu) {
                    dest[0]=dest[1]=dest[2]=0;
                    continue;
                }
                const unsigned char *source=job->pixels+job->step*(sy*job->width+sx);
                for (unsigned c=0;c<3;++c) dest[c]=source[c];
            }
        }
        if (job->mark) job->mark(job,jpeg->rgb,stride*3,y,width,height);
        for (unsigned x=0;x<width;x+=16) {
            dcf_mcu422(jpeg,jpeg->rgb+3*x,stride*3);
            if (jpeg->used>MERGE_JPEG_BUFFER-MERGE_JPEG_MCU_MAX && !merge_jpeg_flush(0,jpeg)) return 0;
        }
    }
    return merge_jpeg_finish(0,jpeg) ? stream.used : 0;
}

static u32 dcf_preview(struct jpeg_workspace *work,const struct dcf_jpeg *job,
                       const struct merge_metadata *metadata,u32 width,u32 height,
                       unsigned char *out,u32 capacity)
{
    u32 used=dcf_encode(work,job,metadata,width,height,out,capacity);
    if (used<=EXIF_PREFIX) return 0;
    /* Keep the embedded JPEG's SOI and move its coding tables after it. */
    used-=EXIF_PREFIX-2;
    for (u32 i=2;i<used;++i) out[i]=out[i+EXIF_PREFIX-2];
    return used;
}

static void jpeg_put16(unsigned char *p,u32 value) { nx_put(p,value,2); }
static void jpeg_put32(unsigned char *p,u32 value) { nx_put(p,value,4); }

static void dcf_mpf(unsigned char marker[MPF_BYTES],u32 primary_bytes,
                    u32 thumb_bytes,u32 small_bytes,u32 preview_bytes)
{
    for (u32 i=0;i<MPF_BYTES;++i) marker[i]=0;
    marker[0]=255;marker[1]=0xe2;marker[3]=MPF_BYTES-2;
    marker[4]='M';marker[5]='P';marker[6]='F';
    unsigned char *t=marker+8;
    jpeg_put32(t,0x002a4949u);jpeg_put32(t+4,8);jpeg_put16(t+8,3);
    jpeg_put16(t+10,0xb000);jpeg_put16(t+12,7);jpeg_put32(t+14,4);jpeg_put32(t+18,0x30303130u);
    jpeg_put16(t+22,0xb001);jpeg_put16(t+24,4);jpeg_put32(t+26,1);jpeg_put32(t+30,3);
    jpeg_put16(t+34,0xb002);jpeg_put16(t+36,7);jpeg_put32(t+38,48);jpeg_put32(t+42,50);
    u32 primary=primary_bytes+thumb_bytes+MPF_BYTES;
    u32 origin=12+MERGE_HEADER_BYTES+thumb_bytes+8;
    jpeg_put32(t+50,0xa0030000u);jpeg_put32(t+54,primary);jpeg_put16(t+62,2);jpeg_put16(t+64,3);
    jpeg_put32(t+66,0x40010001u);jpeg_put32(t+70,small_bytes);jpeg_put32(t+74,primary-origin);
    jpeg_put32(t+82,0x40010002u);jpeg_put32(t+86,preview_bytes);jpeg_put32(t+90,primary+small_bytes-origin);
}

int dcf_jpeg_defer_image(u32 event,u32 argument)
{
    u32 id=__atomic_load_n(&notice_id,__ATOMIC_ACQUIRE);
    if (event!=DCF_JPEG_EVENT || !id || (argument&3u) ||
        argument<0xb0000000u || argument>0xc0000000u-sizeof(notice_payload)) return 0;
    const u32 *notice=(const void *)argument;
    if (notice[0]!=id) return 0;
    u32 expected=NOTICE_EMPTY;
    if (__atomic_compare_exchange_n(&notice_state,&expected,NOTICE_COPYING,0,
                                    __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
        for (u32 i=0;i<sizeof(notice_payload)/sizeof(*notice_payload);++i) notice_payload[i]=notice[i];
        __atomic_store_n(&notice_state,NOTICE_READY,__ATOMIC_RELEASE);
    }
    return 1;
}

static u32 file_status(const char *path)
{
    u32 file[10]={0};
    CALL(0x104d3c01u,void,u32 *,const char *)(file,path);
    u32 status=CALL(0x104d3c05u,u32,u32 *,u32,u32)(file,0,0);
    if (status==FS_OK && !card_close(file)) return 0;
    return status;
}

static int dcf_path_ready(u32 object,u32 id,char drive)
{
    char path[32];
    const char *source=CALL(0x10567f61u,const char *,u32)(object);
    if ((u32)source<0xb0000000u || (u32)source>0xc0000000u-sizeof(path)) return 0;
    u32 length=0;
    while (length<sizeof(path)-1 && source[length]) {
        path[length]=source[length];
        ++length;
    }
    path[length]=0;
    if (length!=29 || path[0]!=drive || !nx_equal((const unsigned char *)path+1,
        (const unsigned char *)":\\DCIM\\",7) || path[16]!='\\' ||
        !nx_equal((const unsigned char *)path+25,(const unsigned char *)".JPG",4) ||
        !valid_path(path+3,1)) return 0;
    u32 folder=0,number=0;
    for (u32 i=8;i<11;++i) {
        if (path[i]<'0' || path[i]>'9') return 0;
        folder=folder*10+(unsigned)(path[i]-'0');
    }
    for (u32 i=21;i<25;++i) {
        if (path[i]<'0' || path[i]>'9') return 0;
        number=number*10+(unsigned)(path[i]-'0');
    }
    if (folder!=dcim_id_folder(id) || number!=((id>>5)&0x3fffu) ||
        file_status(path)!=FILE_MISSING) return 0;
    path[26]='N';path[27]='E';path[28]='F';
    return file_status(path)==FILE_MISSING;
}

static u32 dcf_write(const struct dcf_jpeg *job,u32 object,const unsigned char *data,u32 bytes)
{
    while (bytes) {
        if (!job->allowed(job,0)) return 0;
        u32 count=bytes>DCF_JPEG_CHUNK ? DCF_JPEG_CHUNK : bytes,actual=0;
        const struct { u32 kind;const void *address;u32 capacity; } request={1,job->stage(data,count),count};
        u32 status=CALL(0x10567dadu,u32,u32,const void *,u32,u32 *)(object,&request,count,&actual);
        if (status!=FS_OK || actual!=count) return status==FS_OK ? 0 : status;
        data+=count;
        bytes-=count;
    }
    return FS_OK;
}

struct jpeg_segment { const unsigned char *data; u32 bytes; };

static int dcf_store(const struct dcf_jpeg *job,const struct merge_metadata *metadata,
                     const struct jpeg_segment segments[6])
{
    if (!job->allowed(job,1)) return jpeg_result(job,DCF_JPEG_GUARD,0);
    u32 bytes=0;
    for (u32 i=0;i<6;++i) bytes+=segments[i].bytes;
    _Alignas(8) u32 spec[10]={1},reserved[7]={0},date[2]={0};
    unsigned char flags[4]={0};
    spec[4]=bytes;
    u32 status=CALL(0x10509b5bu,u32,void *,const void *)(date,metadata->date);
    if (status) return jpeg_result(job,DCF_JPEG_DATE,status);

    /* Stock DCF operation 2 reserves one ordinary JPEG on the card. */
    status=CALL(0x10507991u,u32,u32,u32,void *,void *,void *,void *)(
        job->drive-'A',2,flags,date,spec,reserved);
    if (status!=FS_OK) return jpeg_result(job,DCF_JPEG_RESERVE,status);
    u32 id=reserved[2];
    if (reserved[0]!=1 || reserved[1]!=1 || !dcim_card_id(id) ||
        dcim_id_card(id)!=(u32)(job->drive-'A') || (id&15u) ||
        !CALL(0x105094e5u,u32,u32)(id)) return jpeg_result(job,DCF_JPEG_ID,id);
    __atomic_store_n(&job->state->id,id,__ATOMIC_RELAXED);
    u32 stage=DCF_JPEG_OBJECT;
    u32 object=CALL(0x10567c09u,u32,u32)(id);
    status=0;
    if (!object) goto cancel;
    stage=DCF_JPEG_DESTINATION;
    if (!dcf_path_ready(object,id,job->drive)) goto release;
    stage=DCF_JPEG_GUARD;
    if (!job->allowed(job,1)) goto release;
    stage=DCF_JPEG_OPEN;
    status=CALL(0x10567cafu,u32,u32)(object);
    if (status!=FS_OK) goto release;

    for (u32 i=0;i<6 && status==FS_OK;++i)
        status=dcf_write(job,object,segments[i].data,segments[i].bytes);
    if (status==FS_OK && !job->allowed(job,0)) status=0;

    /* Native finalizer owns the open reference and its failed-write cleanup. */
    _Alignas(8) u32 record[14]={0};
    record[0]=id;
    record[2]=(u32)job->context;
    record[6]=status==FS_OK ? bytes : 0;
    __atomic_store_n(&notice_state,NOTICE_EMPTY,__ATOMIC_RELEASE);
    __atomic_store_n(&notice_id,id,__ATOMIC_RELEASE);
    u32 finalized=CALL(0x104ef467u,u32,u32,u32,void *)(object,status==FS_OK ? 0 : 3,record);

    if (status!=FS_OK || finalized) {
        __atomic_store_n(&notice_id,0,__ATOMIC_RELEASE);
        return status!=FS_OK ? jpeg_result(job,DCF_JPEG_WRITE,status) :
            jpeg_result(job,DCF_JPEG_FINALIZE,finalized);
    }

    /* Reparse the closed file before delivering its native notice. A JPEG
     * already committed by the finalizer remains on card if parsing fails. */
    object=CALL(0x10567c09u,u32,u32)(id);
    status=0;
    if (object) {
        CALL(0x10567fffu,void,u32)(object);
        CALL(0x1056788bu,void,u32)(object);
        status=CALL(0x1055e1a1u,u32,u32)(id);
    }
    __atomic_store_n(&notice_id,0,__ATOMIC_RELEASE);
    if (status!=1) return jpeg_result(job,DCF_JPEG_METADATA,status);
    if (__atomic_load_n(&notice_state,__ATOMIC_ACQUIRE)==NOTICE_READY) {
        for (u32 i=0;i<sizeof(notice_payload)/sizeof(*notice_payload);++i) job->state->notice[i]=notice_payload[i];
        job->state->noticed=1;
    }
    return jpeg_result(job,DCF_JPEG_READY,0);

release:
    CALL(0x1056788bu,void,u32)(object);
cancel:
    CALL(0x105070fdu,void,u32)(id);
    return jpeg_result(job,stage,status);
}

static int dcf_save(const struct dcf_jpeg *job)
{
    if ((job->drive!='A' && job->drive!='B') || !job->allowed(job,0) ||
        !z72_photo_capture_hooks_active()) return jpeg_result(job,DCF_JPEG_GUARD,0);
    struct merge_metadata metadata={.job=job};
    if (!CALL(0x103dbfd7u,u32,void *,void *)(0,metadata.date)) return jpeg_result(job,DCF_JPEG_DATE,0);
    const unsigned char *date=metadata.date;
    u32 year=date[0]|((u32)date[1]<<8);
    if (year<1980 || year>2107 || !date[2] || date[2]>12 || !date[3] || date[3]>31 ||
        date[4]>23 || date[5]>59 || date[6]>59) return jpeg_result(job,DCF_JPEG_DATE,0);

    struct z72_buffer workspace={0};
    u32 bytes=sizeof(struct jpeg_workspace)+job->main_limit+THUMB_LIMIT+SMALL_LIMIT+
        job->preview_limit+MPF_BYTES;
    if (!z72_buffer_acquire(&workspace,bytes,Z72_LOCAL_ONLY)) return jpeg_result(job,DCF_JPEG_WORKSPACE,0);
    struct jpeg_workspace *work=(void *)workspace.data;
    unsigned char *main_data=work->data,*thumb_data=main_data+job->main_limit,
        *small_data=thumb_data+THUMB_LIMIT,*preview_data=small_data+SMALL_LIMIT,
        *mpf=preview_data+job->preview_limit;
    u32 thumb=dcf_preview(work,job,&metadata,DCF_JPEG_THUMB_WIDTH,DCF_JPEG_THUMB_HEIGHT,thumb_data,THUMB_LIMIT);
    u32 small=thumb ? dcf_preview(work,job,&metadata,640,424,small_data,SMALL_LIMIT) : 0;
    u32 preview=small ? dcf_preview(work,job,&metadata,DCF_JPEG_PREVIEW_WIDTH,DCF_JPEG_PREVIEW_HEIGHT,
                                    preview_data,job->preview_limit) : 0;
    metadata.thumbnail_bytes=thumb;
    u32 main=preview ? dcf_encode(work,job,&metadata,job->main_width,job->main_height,
                                  main_data,job->main_limit) : 0;
    int success=0;
    if (main>EXIF_PREFIX) {
        u32 app1=MERGE_HEADER_BYTES+8+thumb;
        main_data[4]=(unsigned char)(app1>>8);
        main_data[5]=(unsigned char)app1;
        dcf_mpf(mpf,main,thumb,small,preview);
        unsigned char *context=job->context;
        for (u32 i=0;i<DCF_JPEG_CONTEXT;++i) context[i]=0;
        for (u32 i=0;i<sizeof(metadata.date);++i) context[PHOTO_DATE_OFFSET+i]=metadata.date[i];
        const struct jpeg_segment segments[]={
            {main_data,EXIF_PREFIX},{thumb_data,thumb},{mpf,MPF_BYTES},
            {main_data+EXIF_PREFIX,main-EXIF_PREFIX},{small_data,small},{preview_data,preview},
        };
        success=dcf_store(job,&metadata,segments);
    } else jpeg_result(job,DCF_JPEG_ENCODE,0);
    stream.data=0;
    z72_buffer_release(&workspace);
    return success;
}

int dcf_jpeg_save(const struct dcf_jpeg *job)
{
    u32 idle=0;
    __atomic_store_n(&job->state->id,0,__ATOMIC_RELAXED);
    job->state->noticed=0;
    /* Screenshots and the merge copy share the encoder. Each waits for the other. */
    for (u32 tries=0;!__atomic_compare_exchange_n(&busy,&idle,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE);idle=0) {
        if (++tries>DCF_WAIT_MS/DCF_WAIT_STEP || !job->allowed(job,0)) return jpeg_result(job,DCF_JPEG_GUARD,0);
        CALL(0x103dc539u,void,u32)(DCF_WAIT_STEP);
    }
    int success=dcf_save(job);
    __atomic_store_n(&busy,0,__ATOMIC_RELEASE);
    return success;
}
