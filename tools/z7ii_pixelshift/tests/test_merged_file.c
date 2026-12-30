/* SPDX-License-Identifier: MIT */
/*
 * test_merged_file: the reader of merged files (extensions/plugins/pixel_merge/merged_file.c,
 * compiled from there) on small headers in the layout of each writer, then on truncated and
 * mutated ones. A file is modelled as its header, a declared size and zeros beyond. The
 * reader must never ask for a byte outside the file, and whatever it accepts must be safe to
 * sample.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../../../extensions/plugins/pixel_merge/merged_file.c"

enum { HEADER=16384, WIDTH=8256, HEIGHT=5504 };
struct image {
    unsigned char bytes[HEADER];
    u32 size;
    unsigned char tail[18];
    int fail_at,reads;          /* the read that fails, counting from 1 */
};

static int failures;
static const char *scenario="";
#define CHECK(x) do { if (!(x)) { ++failures; printf("FAIL line %d (%s): %s\n",__LINE__,scenario,#x); } } while (0)

static int image_read(void *context,z72_u32 offset,unsigned char *data,z72_u32 bytes)
{
    struct image *image=context;
    if (offset>image->size || bytes>image->size-offset || bytes>MERGED_SCRATCH_BYTES) {
        fprintf(stderr,"read outside the file: %u+%u of %u\n",offset,bytes,image->size);
        abort();
    }
    if (++image->reads==image->fail_at) return 0;
    for (u32 i=0;i<bytes;++i) {
        u32 at=offset+i;
        data[i]=at<HEADER ? image->bytes[at] : 0;
        if (at>=image->size-sizeof(image->tail)) data[i]=image->tail[at-(image->size-sizeof(image->tail))];
    }
    return 1;
}

static void put(struct image *image,u32 at,u32 value,unsigned count)
{
    for (unsigned i=0;i<count;++i) image->bytes[at+i]=(unsigned char)(value>>(8*i));
}

/* A directory under construction at `at`, offsets relative to base. */
struct ifd { struct image *image; u32 base,at,count,values; };
static struct ifd ifd_at(struct image *image,u32 base,u32 at,u32 values)
{
    return (struct ifd){image,base,at,0,values};
}
static void tag(struct ifd *d,unsigned id,unsigned type,u32 count,u32 value)
{
    u32 entry=d->base+d->at+2+12*d->count++;
    put(d->image,entry,id,2); put(d->image,entry+2,type,2);
    put(d->image,entry+4,count,4); put(d->image,entry+8,value,4);
    put(d->image,d->base+d->at,d->count,2);
}
static u32 data(struct ifd *d,const void *bytes,u32 size)
{
    u32 at=d->values;
    memcpy(d->image->bytes+d->base+at,bytes,size);
    d->values+=(size+1u)&~1u;
    return at;
}
static u32 shorts(struct ifd *d,unsigned a,unsigned b,unsigned c)
{
    const unsigned char v[6]={a,a>>8,b,b>>8,c,c>>8};
    return data(d,v,6);
}
static u32 longs(struct ifd *d,const u32 *v,unsigned count)
{
    u32 at=d->values;
    for (unsigned i=0;i<count;++i) put(d->image,d->base+at+4*i,v[i],4);
    d->values+=4*count;
    return at;
}

/* Capture data as the writers store it, in an Exif directory at exif. */
static void exif(struct image *image,u32 base,u32 at,u32 values)
{
    struct ifd d=ifd_at(image,base,at,values);
    const u32 exposure[]={10,1000},aperture[]={500,100},focal[]={140,10};
    tag(&d,0x829a,5,1,longs(&d,exposure,2));
    tag(&d,0x829d,5,1,longs(&d,aperture,2));
    tag(&d,0x8827,3,1,3200);
    tag(&d,0x9003,2,20,data(&d,"2026:12:25 14:17:41",20));
    tag(&d,0x920a,5,1,longs(&d,focal,2));
    tag(&d,0xa434,2,24,data(&d,"Viltrox AF 14mm f/4.0 Z",24));
}

static void names(struct ifd *d)
{
    tag(d,0x10f,2,18,data(d,"NIKON CORPORATION",18));
    tag(d,0x110,2,12,data(d,"NIKON Z 7_2",12));
}

static const u32 blacks[3]={1008,1008,1008},green=1024,red=2000,blue=1206;

static void make_tiff(struct image *image,unsigned scale)
{
    memset(image,0,sizeof(*image));
    const u32 width=WIDTH*scale,height=HEIGHT*scale;
    put(image,0,0x002a4949u,4); put(image,4,8,4);
    struct ifd d=ifd_at(image,0,8,480);
    tag(&d,256,4,1,width); tag(&d,257,4,1,height);
    tag(&d,258,3,3,shorts(&d,16,16,16));
    tag(&d,259,3,1,1); tag(&d,262,3,1,2);
    names(&d);
    tag(&d,273,4,1,1024); tag(&d,274,3,1,6); tag(&d,277,3,1,3);
    tag(&d,278,4,1,height); tag(&d,279,4,1,width*height*6); tag(&d,284,3,1,1);
    tag(&d,0x8769,4,1,224);
    exif(image,0,224,640);
    image->size=1024+width*height*6;
}

static void make_dng(struct image *image,unsigned scale,int advanced)
{
    memset(image,0,sizeof(*image));
    const u32 width=WIDTH*scale,height=HEIGHT*scale,rows=advanced ? 64 : 128,stride=width*6;
    const u32 count=(height+rows-1)/rows,first=advanced ? 2756 : 2048;
    put(image,0,0x002a4949u,4); put(image,4,8,4);
    struct ifd d=ifd_at(image,0,8,608);
    u32 offsets[256],sizes[256];
    for (u32 i=0;i<count;++i) {
        offsets[i]=first+i*rows*stride;
        sizes[i]=(height-i*rows<rows ? height-i*rows : rows)*stride;
    }
    tag(&d,256,4,1,width); tag(&d,257,4,1,height);
    tag(&d,258,3,3,shorts(&d,16,16,16));
    tag(&d,259,3,1,1); tag(&d,262,3,1,34892);
    names(&d);
    tag(&d,273,4,count,longs(&d,offsets,count));
    tag(&d,274,3,1,1); tag(&d,277,3,1,3); tag(&d,278,4,1,rows);
    tag(&d,279,4,count,longs(&d,sizes,count));
    tag(&d,284,3,1,1);
    if (advanced) {
        const char *software=scale==2 ? "z7ii-extensions ps_core adaptive x2" : "z7ii-extensions ps_core fast x1";
        tag(&d,0x131,2,(u32)strlen(software)+1,data(&d,software,(u32)strlen(software)+1));
    }
    tag(&d,0x8769,4,1,352);
    tag(&d,50706,1,4,0x0401);
    tag(&d,50714,3,3,advanced ? shorts(&d,0,0,0) : shorts(&d,4*blacks[0],4*blacks[1],4*blacks[2]));
    const u32 neutral[]={green,red,green,green,green,blue};
    tag(&d,50728,5,3,longs(&d,neutral,6));
    exif(image,0,352,4200);
    image->size=first+stride*height;
}

enum { NEFX_EXIF=8192, NEFX_NOTE=9000, NEFX_SUB=13000, NEFX_DATA=16000 };
static void make_nefx(struct image *image,unsigned scale)
{
    memset(image,0,sizeof(*image));
    const u32 width=WIDTH*scale,height=HEIGHT*scale,bytes=(width*21/4)*height;
    put(image,0,0x002a4949u,4); put(image,4,8,4);
    struct ifd root=ifd_at(image,0,8,600);
    const u32 subs[]={0,NEFX_SUB};
    names(&root);
    tag(&root,274,3,1,8);
    tag(&root,0x14a,4,2,longs(&root,subs,2));
    tag(&root,0x8769,4,1,NEFX_EXIF);
    exif(image,0,NEFX_EXIF,8400);
    struct ifd e=ifd_at(image,0,NEFX_EXIF,8600);
    e.count=image->bytes[NEFX_EXIF];
    tag(&e,0x927c,7,3000,NEFX_NOTE);
    memcpy(image->bytes+NEFX_NOTE,"Nikon\0\2\x11\0\0II*\0\10\0\0",18);
    struct ifd note=ifd_at(image,NEFX_NOTE+10,8,1200);
    u32 wb[]={2000,1024,1206,1024,1024,1024,1024,1024};
    tag(&note,0x0c,5,4,longs(&note,wb,8));
    const unsigned char black[8]={0xf0,3,0xf0,3,0xf0,3,0xf0,3};
    tag(&note,0x3d,3,4,data(&note,black,8));
    tag(&note,0xe2d,7,16,1400);
    struct ifd sub=ifd_at(image,0,NEFX_SUB,13500);
    tag(&sub,256,4,1,width); tag(&sub,257,4,1,height);
    tag(&sub,258,3,3,shorts(&sub,14,14,14));
    tag(&sub,262,3,1,2); tag(&sub,273,4,1,NEFX_DATA);
    tag(&sub,277,3,1,3); tag(&sub,279,4,1,bytes);
    image->size=NEFX_DATA+bytes;
}

static void make_jpeg(struct image *image,unsigned scale)
{
    memset(image,0,sizeof(*image));
    const u32 width=WIDTH*scale,height=HEIGHT*scale;
    static const unsigned char start[]={0xff,0xd8,0xff,0xe1,4,8,'E','x','i','f',0,0};
    memcpy(image->bytes,start,sizeof(start));
    put(image,12,0x002a4949u,4); put(image,16,8,4);
    struct ifd d=ifd_at(image,12,8,480);
    names(&d);
    tag(&d,274,3,1,3); tag(&d,0x8769,4,1,224);
    exif(image,12,224,640);
    u32 at=12+1024;
    const unsigned char sof[]={0xff,0xc0,0,17,8,height>>8,height,width>>8,width,3,1,0x22,0,2,0x11,1,3,0x11,1};
    memcpy(image->bytes+at,sof,sizeof(sof));
    at+=sizeof(sof);
    const unsigned char sos[]={0xff,0xda,0,12};
    memcpy(image->bytes+at,sos,sizeof(sos));
    image->size=100000;
    image->tail[16]=0xff; image->tail[17]=0xd9;
}

static struct merge_picture picture;
static struct merge_metadata metadata;

static int parse(struct image *image,const char *path)
{
    static const struct merge_picture empty;
    struct merged_scratch *scratch=aligned_alloc(64,sizeof(*scratch));
    struct merged_file file={image_read,image,image->size};
    picture=empty;
    image->reads=0;
    const int result=merged_file_parse(&file,path,&picture,&metadata,scratch);
    free(scratch);
    return result;
}

/* What the playback copy relies on. */
static void check_accepted(const struct image *image)
{
    CHECK(picture.width==WIDTH || picture.width==2*WIDTH);
    CHECK(picture.height==(picture.width==WIDTH ? HEIGHT : 2*HEIGHT));
    CHECK(picture.orientation>=1 && picture.orientation<=8);
    if (picture.format!=MERGE_JPEG) {
        const uint64_t stride=picture.format==MERGE_NEFX ? (picture.width*21u)>>2 : picture.width*6u;
        CHECK((uint64_t)picture.data+stride*picture.height<=image->size);
    }
    for (unsigned c=0;c<3;++c) { CHECK(picture.black[c]<=2048); CHECK(picture.gain[c]<=8192); }
    for (unsigned i=0;i<META_FIELDS;++i) {
        CHECK(metadata.fields[i].size<=64);
        if (merge_metadata_tags[i].type==2 && metadata.fields[i].size)
            CHECK(!metadata.fields[i].data[metadata.fields[i].size-1]);
    }
}

static u32 random_state=1;
static u32 next_random(void)
{
    random_state^=random_state<<13; random_state^=random_state>>17; random_state^=random_state<<5;
    return random_state;
}

static struct image base,copy;

static void fuzz(const char *path,const u32 (*regions)[2],unsigned count)
{
    unsigned accepted=0;
    for (unsigned n=0;n<200000;++n) {
        copy=base;
        const unsigned changes=1+next_random()%4;
        for (unsigned i=0;i<changes;++i) {
            const u32 *region=regions[next_random()%count];
            const u32 at=region[0]+next_random()%(region[1]-region[0]);
            static const u32 interesting[]={0,1,2,4,5,0xff,0x7fff,0x8000,0xffff,0x10000,0x7fffffffu,
                                            0x80000000u,0xfffffff0u,0xffffffffu};
            switch (next_random()%4) {
            case 0: copy.bytes[at]^=(unsigned char)(1u<<(next_random()%8)); break;
            case 1: copy.bytes[at]=(unsigned char)next_random(); break;
            case 2: put(&copy,at,interesting[next_random()%14],4); break;
            default: put(&copy,at,next_random()%(2*copy.size+2),4); break;
            }
        }
        if (!(n%16)) copy.size=next_random()%(copy.size+64);
        if (copy.size<sizeof(copy.tail)) copy.size=sizeof(copy.tail);
        const int result=parse(&copy,path);
        if (result==1) { check_accepted(&copy); ++accepted; }
        else CHECK(result==0);
    }
    printf("%s: %u of 200000 mutations accepted\n",path,accepted);
}

struct layout { const char *path; void (*make)(struct image *); unsigned format; };
static void tiff1(struct image *i) { make_tiff(i,1); }
static void tiff2(struct image *i) { make_tiff(i,2); }
static void dng1(struct image *i) { make_dng(i,1,0); }
static void dng2(struct image *i) { make_dng(i,2,0); }
static void advanced1(struct image *i) { make_dng(i,1,1); }
static void advanced2(struct image *i) { make_dng(i,2,1); }
static void nefx1(struct image *i) { make_nefx(i,1); }
static void jpeg1(struct image *i) { make_jpeg(i,1); }
static void jpeg2(struct image *i) { make_jpeg(i,2); }

int main(void)
{
    static const struct layout layouts[]={
        {"B:\\Synthesis\\PS000001.TIF",tiff1,MERGE_TIFF},{"B:\\Synthesis\\PS000001.TIF",tiff2,MERGE_TIFF},
        {"B:\\Synthesis\\PS000001.DNG",dng1,MERGE_DNG},{"B:\\Synthesis\\PS000001.DNG",dng2,MERGE_DNG},
        {"B:\\Synthesis\\PS000001.DNG",advanced1,MERGE_DNG},{"B:\\Synthesis\\PS000001.DNG",advanced2,MERGE_DNG},
        {"B:\\Synthesis\\PS000001.NEFX",nefx1,MERGE_NEFX},
        {"B:\\Synthesis\\PS000001.JPG",jpeg1,MERGE_JPEG},{"B:\\Synthesis\\PS000001.JPG",jpeg2,MERGE_JPEG}
    };
    for (unsigned n=0;n<sizeof(layouts)/sizeof(*layouts);++n) {
        const struct layout *layout=&layouts[n];
        scenario=layout->path;
        layout->make(&base);
        copy=base;
        CHECK(parse(&copy,layout->path)==1);
        CHECK(picture.format==layout->format);
        CHECK(picture.method==(layout->make==advanced1 ? MERGE_DNG_FAST :
                               layout->make==advanced2 ? MERGE_DNG_ADAPTIVE : layout->format));
        check_accepted(&copy);
        CHECK(metadata.fields[META_APERTURE].size==8);
        CHECK(metadata.fields[META_DATE].size==20);
        CHECK(metadata.fields[META_LENS_MODEL].size==24);
        CHECK(metadata.fields[META_MAKE].size==18);
        const int total=copy.reads;

        /* Colour, as the merge computed it from the first frame. */
        if (layout->make==dng1) {
            const unsigned white=ratio(16383u*1024,16383u-1008);
            CHECK(picture.black[0]==1008 && picture.data==2048 && picture.orientation==1);
            CHECK(picture.gain[0]==(ratio(red*1024,green)*white+512)/1024);
            CHECK(picture.gain[1]==white);
            CHECK(picture.gain[2]==(ratio(blue*1024,green)*white+512)/1024);
        }
        if (layout->make==advanced1) {
            CHECK(!picture.black[0] && !picture.black[2] && picture.data==2756);
            CHECK(picture.gain[0]==ratio(red*1024,green) && picture.gain[1]==1024 &&
                  picture.gain[2]==ratio(blue*1024,green));
        }
        if (layout->make==nefx1) {
            const unsigned white=ratio(16383u*1024,16383u-1008);
            CHECK(picture.black[1]==1008 && picture.data==NEFX_DATA && picture.orientation==8);
            CHECK(picture.gain[0]==(2000*white+512)/1024);
            CHECK(picture.gain[2]==(1206*white+512)/1024);
        }

        /* Unfinished files: one byte short, and cut anywhere. */
        copy=base; --copy.size;
        if (layout->format==MERGE_JPEG) copy.tail[16]=copy.tail[17]=0;
        CHECK(parse(&copy,layout->path)==0);
        if (layout->format!=MERGE_JPEG) {
            for (u32 size=0;size<HEADER+4096;size+=size<2100 ? 1 : 97) {
                copy=base; copy.size=size;
                if (size<sizeof(copy.tail)) copy.size=sizeof(copy.tail);
                CHECK(parse(&copy,layout->path)==0);
            }
            copy=base; copy.size=base.size/2;
            CHECK(parse(&copy,layout->path)==0);
        } else {
            for (u32 size=sizeof(copy.tail);size<4000;++size) {
                /* Cut short, the file no longer ends with the end-of-image marker. */
                copy=base; copy.size=size; memset(copy.tail,0,sizeof(copy.tail));
                CHECK(parse(&copy,layout->path)==0);
            }
            /* The 16 bytes merge_make_unique appends after a finished file. */
            copy=base; memset(copy.tail,0x55,sizeof(copy.tail)); copy.tail[0]=0xff; copy.tail[1]=0xd9;
            CHECK(parse(&copy,layout->path)==1);
        }
        /* A larger file: the stamp of merge_make_unique. */
        copy=base; copy.size+=16;
        if (layout->format!=MERGE_JPEG) CHECK(parse(&copy,layout->path)==1);

        for (int fail=1;fail<=total;++fail) {
            copy=base; copy.fail_at=fail;
            CHECK(parse(&copy,layout->path)==-1);
        }
    }

    /* A file of one kind under another extension is not a merge. */
    scenario="kinds";
    static const char *const paths[]={"B:\\Synthesis\\PS000001.TIF","B:\\Synthesis\\PS000001.DNG",
        "B:\\Synthesis\\PS000001.NEFX","B:\\Synthesis\\PS000001.JPG"};
    void (*const makers[4])(struct image *)={tiff1,dng1,nefx1,jpeg1};
    for (unsigned m=0;m<4;++m) for (unsigned p=0;p<4;++p) {
        makers[m](&copy);
        CHECK(parse(&copy,paths[p])==(m==p));
    }

    /* Single wrong fields. */
    scenario="fields";
    struct { void (*make)(struct image *); const char *path; u32 at,value,bytes; } wrong[]={
        {tiff1,paths[0],8+2+12*0+8,1234,4},       /* width */
        {tiff1,paths[0],8+2+12*3+8,8,2},          /* compression */
        {tiff1,paths[0],8+2+12*7+8,2048,4},       /* strip offset */
        {tiff1,paths[0],8+2+12*8+8,9,2},          /* orientation */
        {dng1,paths[1],8+2+12*15+8,0,4},          /* no DNGVersion count */
        {dng1,paths[1],608+86,0,4},
        {nefx1,paths[2],NEFX_NOTE+10+8+2+12*2,0xe2f,2},   /* no result tag */
        {jpeg1,paths[3],12+1024+4,12,1},          /* precision */
        {jpeg1,paths[3],4,9,1},                   /* another APP1 */
    };
    for (unsigned n=0;n<sizeof(wrong)/sizeof(*wrong);++n) {
        wrong[n].make(&copy);
        put(&copy,wrong[n].at,wrong[n].value,wrong[n].bytes);
        if (parse(&copy,wrong[n].path)!=0) { ++failures; printf("FAIL wrong field %u accepted\n",n); }
    }
    /* A DNG whose strips are not one block of rows. */
    dng1(&copy);
    u32 strips=nx_u32(nx_entry(copy.bytes+8,273)+8);
    put(&copy,strips+4,nx_u32(copy.bytes+strips+4)+2,4);
    CHECK(parse(&copy,paths[1])==0);

    static const u32 small[][2]={{0,700},{224,900}};
    static const u32 dng_regions[][2]={{0,340},{352,440},{600,1200},{4200,4300}};
    static const u32 nefx_regions[][2]={{0,200},{600,700},{NEFX_EXIF,NEFX_EXIF+100},
        {NEFX_NOTE,NEFX_NOTE+80},{NEFX_NOTE+1200,NEFX_NOTE+1260},{NEFX_SUB,NEFX_SUB+100}};
    static const u32 jpeg_regions[][2]={{0,120},{236,320},{1036,1070}};
    scenario="mutations";
    make_tiff(&base,1); fuzz(paths[0],small,2);
    make_dng(&base,1,0); fuzz(paths[1],dng_regions,4);
    make_dng(&base,2,1); fuzz(paths[1],dng_regions,4);
    make_nefx(&base,1); fuzz(paths[2],nefx_regions,6);
    make_jpeg(&base,2); fuzz(paths[3],jpeg_regions,3);

    printf("test_merged_file: %s (%d failures)\n",failures ? "FAIL" : "OK",failures);
    return failures!=0;
}
