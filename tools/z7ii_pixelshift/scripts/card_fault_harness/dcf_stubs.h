/* SPDX-License-Identifier: MIT */
/* Host model of the DCF JPEG lifecycle and of the DCF catalogue, for the playback proxy
 * (proxy.c and sdk/storage/dcf_jpeg.c) and its link (link.c). Included by card_sim.c after
 * its card model. A reserved photo is
 * B:\DCIM\100NZ7_2\DSC_NNNN.JPG with the next free number. Env: HARNESS_PROXY=1 saves the
 * proxy after a successful merge; HARNESS_RESERVE_FAIL=1 refuses the reservation. */
#include <time.h>
static unsigned proxy_published;
static unsigned reserved_number;
static int reserved_handle;
static char reserved_path[64];
/* The native notice payload of the last saved photo (dcf_jpeg_defer_image reads it). */
u32 harness_notice[5];

#define DCF_OBJECT 0x40000000u

static u32 st_date(void *out,const void *date) { (void)out; (void)date; return 0; }
static u32 st_clock(int zone,unsigned char *date)
{
    static const unsigned char now[12]={0xea,0x07,12,29,10,20,30};
    (void)zone;
    memcpy(date,now,sizeof now);
    return 1;
}
static u32 st_reserve(u32 card_index,u32 operation,void *flags,void *date,void *spec,u32 *reserved)
{
    (void)flags; (void)date; (void)spec;
    if (operation!=2 || getenv("HARNESS_RESERVE_FAIL")) return 1;
    char path[64],host[512];
    unsigned highest=0;
    for (unsigned n=1;n<=9999;++n) {
        static const char *const types[]={"NEF","JPG","DNG"};
        for (unsigned t=0;t<3;++t) {
            struct stat st;
            snprintf(path,sizeof path,"%c:\\DCIM\\100NZ7_2\\DSC_%04u.%s",'A'+card_index,n,types[t]);
            host_path(path,host,sizeof host);
            if (!lstat(host,&st)) highest=n;
        }
    }
    reserved_number=highest+1;
    snprintf(reserved_path,sizeof reserved_path,"%c:\\DCIM\\100NZ7_2\\DSC_%04u.JPG",'A'+card_index,reserved_number);
    reserved[0]=reserved[1]=1;
    reserved[2]=(card_index<<29)|(100u<<19)|(reserved_number<<5);
    return FS_OK;
}
static u32 st_valid(u32 id) { return id; }
static u32 st_dcf_object(u32 id) { (void)id; return DCF_OBJECT; }
static u32 st_dcf_open(u32 object)
{
    (void)object;
    if (card_op("dcf_open",reserved_path,0)) return 1;
    reserved_handle=open_handle(reserved_path,"w+b",1);
    return reserved_handle<0 ? 1 : FS_OK;
}
static u32 st_dcf_write(u32 object,const void *request,u32 bytes,u32 *actual)
{
    const struct request *r=request;
    (void)object;
    int f=card_op("dcf_write",reserved_path,bytes);
    *actual=0;
    if (f==K_ERROR || f==K_REMOVE || reserved_handle<=0) return OP_ERROR;
    *actual=(u32)store((u32)reserved_handle,r->buffer,f==K_SHORT ? bytes/2 : bytes);
    return *actual==bytes ? FS_OK : OP_ERROR;
}
static u32 st_dcf_finalize(u32 object,u32 result,void *record)
{
    (void)object; (void)record;
    int f=card_op("dcf_close",reserved_path,0);
    close_handle((u32)reserved_handle);
    reserved_handle=0;
    if (result || f) {
        char host[512];
        host_path(reserved_path,host,sizeof host);
        unlink(host);
        return f ? 1 : 0;
    }
    harness_notice[0]=(100u<<19)|(reserved_number<<5)|((u32)(reserved_path[0]-'A')<<29);
    dcf_jpeg_defer_image(DCF_JPEG_EVENT,0);
    return 0;
}
static u32 st_dcf_parse(u32 id) { (void)id; return 1; }
static void st_dcf_discard(u32 id) { (void)id; }
static void *st_copy(void *to,const void *from,u32 bytes) { return memcpy(to,from,bytes); }
static void *st_slot(u32 index) { (void)index; return reserved_path; }
static u32 st_ready(void *slot,u32 zero,u32 *ready,u32 *answered)
{
    (void)slot; (void)zero;
    *ready=*answered=1;
    return FS_OK;
}

/* One physical file of the catalogue: ID to B:\DCIM\100NZ7_2\DSC_NNNN.JPG, or .NEF with
 * bit 0. The time is the host modification time, protected the missing write permission. */
static u32 st_catalogue(u32 id,void *out,u32 *physical)
{
    struct {
        u32 id,name;
        unsigned char capacity,attributes;
        unsigned short date[3];
        u32 size,high,tail[10];
    } *entry=out;
    char path[64],host[512];
    struct stat st;
    snprintf(path,sizeof path,"%c:\\DCIM\\100NZ7_2\\DSC_%04u.%s",'A'+(id>>29),
             (id>>5)&0x3fffu,id&1u ? "NEF" : "JPG");
    host_path(path,host,sizeof host);
    if (lstat(host,&st)) {
        /* A DNG is catalogued as a NEF. */
        const size_t n=strlen(host);
        if (!(id&1u) || !getenv("HARNESS_DNG")) return 0x043a0084u;
        memcpy(host+n-3,"DNG",3);
        if (lstat(host,&st)) return 0x043a0084u;
    }
    entry->id=id;
    entry->attributes=!(st.st_mode&S_IWUSR);
    /* FAT date and time, as in the native catalogue. */
    const time_t modified=st.st_mtime;
    struct tm *t=gmtime(&modified);
    entry->date[0]=(unsigned short)((t->tm_year-80)<<9|(t->tm_mon+1)<<5|t->tm_mday);
    entry->date[1]=(unsigned short)(t->tm_hour<<11|t->tm_min<<5|t->tm_sec>>1);
    entry->size=(u32)st.st_size;
    *physical=1;
    return 0x043a0080u;
}

static void *dcf_call(unsigned long a)
{
    switch (a) {
    case 0x105072efu: return (void *)st_catalogue;
    case 0x103dbfd7u: return (void *)st_clock;
    case 0x10509b5bu: return (void *)st_date;
    case 0x10507991u: return (void *)st_reserve;
    case 0x105094e5u: return (void *)st_valid;
    case 0x10567c09u: return (void *)st_dcf_object;
    case 0x10567cafu: return (void *)st_dcf_open;
    case 0x10567dadu: return (void *)st_dcf_write;
    case 0x104ef467u: return (void *)st_dcf_finalize;
    case 0x1055e1a1u: return (void *)st_dcf_parse;
    case 0x10567fffu:
    case 0x105070fdu: return (void *)st_dcf_discard;
    case 0x10360facu: return (void *)st_copy;
    case 0x10509395u: return (void *)st_slot;
    case 0x10495c1du: return (void *)st_ready;
    }
    return 0;
}

int z72_photo_capture_hooks_active(void) { return 1; }
void z72_photo_publish_image_native(u32 event,u32 argument) { (void)event; (void)argument; ++proxy_published; }
#ifndef HARNESS_DUAL
void z72_diagnostics_text(struct z72_diagnostic_log *l,const char *key,const char *value)
{ (void)l; fprintf(stderr,"%s=%s\n",key,value); }
void z72_diagnostics_u32(struct z72_diagnostic_log *l,const char *key,z72_u32 value)
{ (void)l; fprintf(stderr,"%s=%u\n",key,value); }
#endif
