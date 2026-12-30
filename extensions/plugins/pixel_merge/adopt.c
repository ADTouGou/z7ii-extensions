/* SPDX-License-Identifier: MIT */
#include "adopt.h"
#include "link.h"
#include "proxy.h"
#include "card_read.h"
#include "dcim_catalog.h"
#include "nef_file.h"
#include "delete_hooks.h"
#include "work_buffer.h"
#include "../dng_playback/dng_playback.h"

typedef z72_u32 u32;

/* The tail, after the merged file as it was written:
 *   directories and their values, ADOPT_DIRECTORY bytes
 *   thumbnail, 160x120 RGB (small grid)
 *   Nikon MakerNote with only the 640x424 preview (large grid)
 *   the 8256x5504 JPEG (zoom) and the 1620x1080 JPEG (full screen)
 * Playback finds each of them as in a NEF. The root pointer in the header changes last. */
enum {
    ADOPT_DIRECTORY=MERGE_TAIL_DIRECTORY, ADOPT_ALIGN=MERGE_TAIL_ALIGN, ADOPT_CHUNK=65536, ADOPT_PATH=29, ADOPT_ENTRIES=40,
    ADOPT_THUMB=3*MERGE_THUMB_WIDTH*MERGE_THUMB_HEIGHT, ADOPT_NOTE=154,
    PHOTO_EXIF=12+1024, PHOTO_MPF=128, PHOTO_LIMIT=64u<<20,
    TYPE_SHORT=3, TYPE_LONG=4, TYPE_RATIONAL=5, TYPE_UNDEFINED=7
};

struct adopt_photo { u32 header,full,small,small_bytes,preview,preview_bytes; };
struct adopt_work {
    _Alignas(64) unsigned char chunk[ADOPT_CHUNK+64];   /* next bytes to write */
    _Alignas(64) unsigned char input[ADOPT_CHUNK+64];
    _Alignas(64) unsigned char scan[NX_SCAN_BYTES];
    _Alignas(64) unsigned char tail[ADOPT_DIRECTORY];
    unsigned char note[ADOPT_NOTE];
    unsigned char thumb[ADOPT_THUMB];
    u32 file[10],photo[10];
    u32 at,used;                /* file offset of the chunk, bytes in it */
    u32 base,filled;            /* file offset of the directories, bytes in them */
    int (*stop)(void);
    u32 card,handle,generation;
};

static int adopt_same_card(const struct adopt_work *work)
{
    return z72_card_handle(work->card)==work->handle && z72_card_generation(work->card)==work->generation;
}

/* Every step opens its file by name: never go on with the same name on another card. */
static int adopt_stopped(const struct adopt_work *work)
{
    return !adopt_same_card(work) || work->stop();
}

int merge_adopt_ready(void) { return dng_playback_ready(); }

/* ---- the directories ---- */

static u32 adopt_value(struct adopt_work *work,const void *data,u32 bytes)
{
    const unsigned char *source=data;
    work->filled=(work->filled+3)&~3u;
    if (bytes>ADOPT_DIRECTORY-work->filled) { work->filled=ADOPT_DIRECTORY; return 0; }
    const u32 at=work->filled;
    for (u32 i=0;i<bytes;++i) work->tail[at+i]=source[i];
    work->filled+=bytes;
    return work->base+at;
}

struct adopt_ifd { unsigned char data[2+NX_ENTRY*ADOPT_ENTRIES+4]; };

static void adopt_entry(struct adopt_ifd *ifd,unsigned tag,unsigned type,u32 count,u32 value)
{
    if (nx_u16(ifd->data)<ADOPT_ENTRIES) nx_insert_typed(ifd->data,tag,type,count,value);
}

static u32 adopt_close(struct adopt_work *work,struct adopt_ifd *ifd)
{
    const u32 bytes=2+NX_ENTRY*nx_u16(ifd->data);
    nx_put(ifd->data+bytes,0,4);
    return adopt_value(work,ifd->data,bytes+4);
}

static void adopt_open(struct adopt_ifd *ifd,u32 resolution)
{
    nx_put(ifd->data,0,2);
    adopt_entry(ifd,0x11a,TYPE_RATIONAL,1,resolution);
    adopt_entry(ifd,0x11b,TYPE_RATIONAL,1,resolution);
    adopt_entry(ifd,0x128,TYPE_SHORT,1,2);
}

static u32 adopt_jpeg(struct adopt_work *work,u32 resolution,u32 offset,u32 bytes)
{
    struct adopt_ifd ifd;
    adopt_open(&ifd,resolution);
    adopt_entry(&ifd,0xfe,TYPE_LONG,1,1);
    adopt_entry(&ifd,0x103,TYPE_SHORT,1,6);
    adopt_entry(&ifd,0x201,TYPE_LONG,1,offset);
    adopt_entry(&ifd,0x202,TYPE_LONG,1,bytes);
    adopt_entry(&ifd,0x213,TYPE_SHORT,1,2);
    return adopt_close(work,&ifd);
}

/* Tags that describe the merged samples. The others stay in the first directory. */
static int adopt_raw_tag(unsigned tag)
{
    static const unsigned short tags[]={0x100,0x101,0x102,0x103,0x106,0x111,0x115,0x116,0x117,0x11c,
        50712,50713,50714,50717,50829,51022};
    for (u32 i=0;i<sizeof(tags)/sizeof(*tags);++i) if (tags[i]==tag) return 1;
    return 0;
}

/* The MakerNote: version and preview directory. Offsets count from its own TIFF header. */
static void adopt_note(unsigned char note[ADOPT_NOTE],u32 bytes)
{
    static const unsigned char start[]={'N','i','k','o','n',0,2,0x11,0,0,'I','I','*',0,8,0,0,0};
    enum { FIRST=sizeof(start), PREVIEW=8+2+2*NX_ENTRY+4, VALUES=PREVIEW+2+7*NX_ENTRY+4 };
    _Static_assert(10+VALUES+16==ADOPT_NOTE,"MakerNote size");
    for (u32 i=0;i<ADOPT_NOTE;++i) note[i]=i<sizeof(start) ? start[i] : 0;
    nx_insert_typed(note+FIRST,1,TYPE_UNDEFINED,4,0x31313230u);
    nx_insert_typed(note+FIRST,0x11,TYPE_LONG,1,PREVIEW);
    unsigned char *preview=note+10+PREVIEW;
    nx_insert_typed(preview,0x103,TYPE_SHORT,1,6);
    nx_insert_typed(preview,0x11a,TYPE_RATIONAL,1,VALUES);
    nx_insert_typed(preview,0x11b,TYPE_RATIONAL,1,VALUES+8);
    nx_insert_typed(preview,0x128,TYPE_SHORT,1,2);
    nx_insert_typed(preview,0x201,TYPE_LONG,1,VALUES+16);
    nx_insert_typed(preview,0x202,TYPE_LONG,1,bytes);
    nx_insert_typed(preview,0x213,TYPE_SHORT,1,2);
    for (u32 i=0;i<2;++i) {
        nx_put(note+10+VALUES+8*i,300,4);
        nx_put(note+10+VALUES+8*i+4,1,4);
    }
}

static int adopt_directory(struct adopt_work *work,u32 offset,struct adopt_ifd *ifd)
{
    if (!nx_directory(work->scan,work->file,offset)) return 0;
    const u32 count=nx_u16(work->scan);
    if (!count || count>ADOPT_ENTRIES) return 0;
    for (u32 i=0;i<2+NX_ENTRY*count;++i) ifd->data[i]=work->scan[i];
    return 1;
}

/* Fills the directories. Returns the offset of the new root, or 0. */
static u32 adopt_directories(struct adopt_work *work,const struct adopt_photo *photo,u32 thumb,
                             u32 note,u32 jpeg)
{
    struct adopt_ifd old,ifd,raw;
    if (!adopt_directory(work,MERGE_ROOT_DIRECTORY,&old) || nx_entry(old.data,0x14a)) return 0;
    const u32 exif=nx_tag_value(old.data,0x8769,TYPE_LONG);
    static const u32 dots[2]={300,1};
    static const unsigned short bits[3]={8,8,8};
    const u32 resolution=adopt_value(work,dots,sizeof(dots)),depth=adopt_value(work,bits,sizeof(bits));

    /* Exif, with the MakerNote. Its values stay where they are. */
    if (exif) {
        if (!adopt_directory(work,exif,&ifd) || nx_entry(ifd.data,0x927c)) return 0;
    } else nx_put(ifd.data,0,2);
    adopt_entry(&ifd,0x927c,TYPE_UNDEFINED,ADOPT_NOTE+photo->small_bytes,note);
    const u32 new_exif=adopt_close(work,&ifd);

    u32 subs[3];
    subs[0]=adopt_jpeg(work,resolution,jpeg,photo->full);
    subs[2]=adopt_jpeg(work,resolution,jpeg+photo->preview-photo->header,photo->preview_bytes);
    adopt_open(&raw,resolution);
    adopt_entry(&raw,0xfe,TYPE_LONG,1,0);
    adopt_open(&ifd,resolution);
    for (u32 i=0;i<nx_u16(old.data);++i) {
        const unsigned char *entry=old.data+2+NX_ENTRY*i;
        const unsigned tag=nx_u16(entry);
        if (tag==0xfe || tag==0x8769 || tag==0x11a || tag==0x11b || tag==0x128) continue;
        adopt_entry(adopt_raw_tag(tag) ? &raw : &ifd,tag,nx_u16(entry+2),nx_u32(entry+4),nx_u32(entry+8));
    }
    subs[1]=adopt_close(work,&raw);
    adopt_entry(&ifd,0xfe,TYPE_LONG,1,1);
    adopt_entry(&ifd,0x100,TYPE_LONG,1,MERGE_THUMB_WIDTH);
    adopt_entry(&ifd,0x101,TYPE_LONG,1,MERGE_THUMB_HEIGHT);
    adopt_entry(&ifd,0x102,TYPE_SHORT,3,depth);
    adopt_entry(&ifd,0x103,TYPE_SHORT,1,1);
    adopt_entry(&ifd,0x106,TYPE_SHORT,1,2);
    adopt_entry(&ifd,0x111,TYPE_LONG,1,thumb);
    adopt_entry(&ifd,0x115,TYPE_SHORT,1,3);
    adopt_entry(&ifd,0x116,TYPE_LONG,1,MERGE_THUMB_HEIGHT);
    adopt_entry(&ifd,0x117,TYPE_LONG,1,ADOPT_THUMB);
    adopt_entry(&ifd,0x11c,TYPE_SHORT,1,1);
    adopt_entry(&ifd,0x14a,TYPE_LONG,3,adopt_value(work,subs,sizeof(subs)));
    adopt_entry(&ifd,0x8769,TYPE_LONG,1,new_exif);
    const u32 root=adopt_close(work,&ifd);
    return work->filled<ADOPT_DIRECTORY ? root : 0;
}

/* ---- the photo ---- */

/* The layout that dcf_jpeg.c writes: Exif with a thumbnail, the MPF index, the main image,
 * then the 640x424 and the 1620x1080 images. */
static int adopt_layout(struct adopt_work *work,struct adopt_photo *photo)
{
    const u32 size=work->photo[6];
    const unsigned char *data=work->input;
    if (work->photo[7] || size<ADOPT_CHUNK || size>PHOTO_LIMIT ||
        !nx_read(work->photo,0,work->input,ADOPT_CHUNK)) return 0;
    if (data[0]!=0xff || data[1]!=0xd8 || data[2]!=0xff || data[3]!=0xe1) return 0;
    const u32 mpf=4+((u32)data[4]<<8|data[5]);
    if (mpf<PHOTO_EXIF || mpf>ADOPT_CHUNK-PHOTO_MPF-4) return 0;
    const unsigned char *t=data+mpf;
    if (t[0]!=0xff || t[1]!=0xe2 || t[2] || t[3]!=PHOTO_MPF-2 || t[4]!='M' || t[5]!='P' || t[6]!='F' ||
        t[PHOTO_MPF]!=0xff || t[PHOTO_MPF+1]!=0xdb) return 0;
    t+=8;
    const u32 main=nx_u32(t+54),origin=mpf+8;
    photo->header=mpf+PHOTO_MPF;
    photo->small_bytes=nx_u32(t+70);
    photo->small=origin+nx_u32(t+74);
    photo->preview_bytes=nx_u32(t+86);
    photo->preview=origin+nx_u32(t+90);
    if (main<=photo->header || main>size || photo->small!=main || photo->small_bytes<4 ||
        photo->small_bytes>size-main || photo->preview!=main+photo->small_bytes ||
        photo->preview_bytes<4 || photo->preview_bytes!=size-photo->preview) return 0;
    /* The main image without Exif and MPF: zoom reads it only with its tables at the start.
     * The end of the index makes room for a new start marker. */
    photo->header-=2;
    photo->full=main-photo->header;
    for (u32 i=0;i<2;++i)
        if (!nx_read(work->photo,i ? photo->preview : photo->small,work->scan,8) ||
            work->scan[0]!=0xff || work->scan[1]!=0xd8) return 0;
    return 1;
}

/* ---- writing ---- */

static int adopt_flush(struct adopt_work *work)
{
    if (work->used && (adopt_stopped(work) || !nx_write(work->file,work->at,work->chunk,work->used))) return 0;
    work->at+=work->used;
    work->used=0;
    return 1;
}

static int adopt_put(struct adopt_work *work,const unsigned char *data,u32 bytes)
{
    while (bytes) {
        u32 count=ADOPT_CHUNK-work->used;
        if (count>bytes) count=bytes;
        if (data) {
            Z72_CARD_CALL(0x10360facu,void,void *,const void *,u32)(work->chunk+work->used,data,count);
            data+=count;
        } else for (u32 i=0;i<count;++i) work->chunk[work->used+i]=0;
        work->used+=count;
        bytes-=count;
        if (work->used==ADOPT_CHUNK && !adopt_flush(work)) return 0;
    }
    return 1;
}

static int adopt_pad(struct adopt_work *work,u32 offset)
{
    return adopt_put(work,0,offset-work->at-work->used);
}

static int adopt_copy(struct adopt_work *work,u32 offset,u32 bytes,int start)
{
    if (!nx_seek(work->photo,offset)) return 0;
    while (bytes) {
        const u32 count=bytes<ADOPT_CHUNK ? bytes : ADOPT_CHUNK;
        if (!nx_read_current(work->photo,work->input,count)) return 0;
        if (start) { work->input[0]=0xff; work->input[1]=0xd8; start=0; }
        if (!adopt_put(work,work->input,count)) return 0;
        bytes-=count;
    }
    return 1;
}

/* The header of the DNG, with this root directory. */
static int adopt_root(struct adopt_work *work,u32 root)
{
    if (!nx_read(work->file,0,work->scan,8) || nx_u32(work->scan)!=0x002a4949u) return 0;
    nx_put(work->scan+4,root,4);
    return nx_write(work->file,0,work->scan,8);
}

/* After an interruption the root may already be in the tail that is about to be rewritten. */
static int adopt_restore(struct adopt_work *work,const struct merge_big_file *file)
{
    if (!nx_open(work->file,file->path)) return 0;
    int ok=!work->file[7] && !adopt_stopped(work) && nx_read(work->file,0,work->scan,8) && nx_u32(work->scan)==0x002a4949u;
    const u32 root=nx_u32(work->scan+4);
    if (ok && root!=MERGE_ROOT_DIRECTORY)
        ok=merge_tail_root(root,file->size) && root<work->file[6] && adopt_root(work,MERGE_ROOT_DIRECTORY);
    return nx_close(work->file) && ok;
}

/* Appends the tail. Returns the new root, or 0. */
static u32 adopt_append(struct adopt_work *work,const struct merge_big_file *file,
                        const struct adopt_photo *photo)
{
    work->base=(file->size+ADOPT_ALIGN-1)&~(ADOPT_ALIGN-1u);
    const u32 thumb=work->base+ADOPT_DIRECTORY,note=thumb+ADOPT_THUMB;
    const u32 jpeg=(note+ADOPT_NOTE+photo->small_bytes+ADOPT_ALIGN-1)&~(ADOPT_ALIGN-1u);
    for (u32 i=0;i<ADOPT_DIRECTORY;++i) work->tail[i]=0;
    work->filled=0;
    if (!nx_open(work->file,file->path)) return 0;
    u32 root=work->file[7] || work->file[6]<file->size || adopt_stopped(work) ? 0 : adopt_directories(work,photo,thumb,note,jpeg);
    adopt_note(work->note,photo->small_bytes);
    work->at=file->size;
    work->used=0;
    const u32 bytes=photo->preview+photo->preview_bytes-photo->header;
    if (root && !(adopt_pad(work,work->base) && adopt_put(work,work->tail,ADOPT_DIRECTORY) &&
        adopt_put(work,work->thumb,ADOPT_THUMB) && adopt_put(work,work->note,ADOPT_NOTE) &&
        adopt_copy(work,photo->small,photo->small_bytes,0) && adopt_pad(work,jpeg) &&
        adopt_copy(work,photo->header,bytes,1) && adopt_flush(work))) root=0;
    if (!nx_close(work->file)) root=0;
    return root;
}

/* The directories as the card returns them, then the header. */
static int adopt_commit(struct adopt_work *work,const struct merge_big_file *file,u32 root)
{
    if (!nx_open(work->file,file->path)) return 0;
    int ok=nx_read(work->file,work->base,work->scan,ADOPT_DIRECTORY) &&
        nx_equal(work->scan,work->tail,ADOPT_DIRECTORY) && !adopt_stopped(work) && adopt_root(work,root);
    return nx_close(work->file) && ok;
}

/* 1: this file is on the card, with at least this size when one is given. */
static int adopt_there(const char *path,u32 size)
{
    u32 probe[10];
    if (!card_open(probe,path)) return 0;
    const int there=!size || (!probe[7] && probe[6]>=size);
    (void)card_close(probe);
    return there;
}

static u32 adopt_result(const struct adopt_work *work,u32 otherwise)
{
    return adopt_stopped(work) ? (u32)ADOPT_LATER : otherwise;
}

static u32 adopt_run(struct adopt_work *work,const char *path,
                     const struct merge_picture *(*parse)(const char *path))
{
    struct merge_big_file file;
    u32 id;
    char photo_path[96],new_path[ADOPT_PATH+1];
    if (!merge_link_photo(path,&id,&file) || file.size>0x7ff00000u-PHOTO_LIMIT ||
        !nx_photo_path(id,photo_path,".JPG")) return ADOPT_SKIP;
    work->card=dcim_id_card(id);
    work->handle=z72_card_handle(work->card);
    work->generation=z72_card_generation(work->card);
    u32 length=0;
    while (photo_path[length]) ++length;
    if (length!=ADOPT_PATH || photo_path[0]!=path[0]) return ADOPT_SKIP;
    for (u32 i=0;i<=ADOPT_PATH;++i) new_path[i]=photo_path[i];
    /* A photo with this number in raw keeps it: both would be one entry in playback. */
    new_path[ADOPT_PATH-3]='N';
    new_path[ADOPT_PATH-2]='E';
    new_path[ADOPT_PATH-1]='F';
    if (adopt_there(new_path,0)) return ADOPT_SKIP;
    new_path[ADOPT_PATH-3]='D';
    new_path[ADOPT_PATH-2]='N';
    new_path[ADOPT_PATH-1]='G';
    if (adopt_there(new_path,0)) return ADOPT_SKIP;
    if (!merge_big_file_same(&file)) return ADOPT_SKIP;
    if (adopt_stopped(work)) return ADOPT_LATER;
    if (!adopt_restore(work,&file)) return ADOPT_RETRY;
    const struct merge_picture *picture=parse(path);
    if (!picture) return ADOPT_SKIP;
    if (!merge_proxy_thumbnail(picture,work->thumb,work->stop)) return adopt_result(work,ADOPT_RETRY);

    struct adopt_photo photo;
    if (!card_open(work->photo,photo_path)) return ADOPT_RETRY;
    const int known=adopt_layout(work,&photo);
    const u32 root=known ? adopt_append(work,&file,&photo) : 0;
    const int closed=card_close(work->photo);
    if (!known) return ADOPT_SKIP;
    if (!root || !closed || !adopt_commit(work,&file,root)) return adopt_result(work,ADOPT_RETRY);

    /* From here on the photo and the DNG share a number, as a RAW and JPEG pair does. */
    if (adopt_stopped(work)) return ADOPT_LATER;
    if (Z72_CARD_CALL(0x105beb5bu,u32,const char *,const char *)(path,new_path)) return ADOPT_RETRY;
    const u32 bytes=work->at;
    if (!adopt_there(new_path,bytes)) return ADOPT_RETRY;
    (void)merge_link_forget(path);
    if (adopt_same_card(work) && adopt_there(new_path,bytes))
        (void)Z72_CARD_CALL(0x105beb81u,u32,const char *)(photo_path);
    dng_playback_refresh(dcim_id_card(id),dcim_id_folder(id));
    return ADOPT_DONE;
}

unsigned merge_adopt(const char *path,const struct merge_picture *(*parse)(const char *path),
                     int (*stop_requested)(void))
{
    struct z72_buffer storage={0};
    u32 result=ADOPT_RETRY;
    if (z72_buffer_acquire(&storage,sizeof(struct adopt_work),Z72_LOCAL_ONLY)) {
        struct adopt_work *work=(void *)storage.data;
        work->stop=stop_requested;
        result=adopt_run(work,path,parse);
    }
    z72_buffer_release(&storage);
    return result;
}
