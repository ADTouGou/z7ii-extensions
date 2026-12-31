/* SPDX-License-Identifier: MIT */
/*
 * test_merge_link: the deletion rules of the merged-picture links
 * (extensions/plugins/pixel_merge/link.c, compiled from there) on a simulated card and
 * catalogue. Every single doubt or mismatch must keep the big file.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MERGE_LINK_PLATFORM
static void *fake_call(unsigned address);
#define Z72_CARD_CALL(a,r,...) ((r (*)(__VA_ARGS__))fake_call(a))

static char link_ready_drive(unsigned card);
static int link_powering_off(void);
static int link_merge_active(void);
static void link_sleep(unsigned milliseconds);
static int link_start_task(void (*worker)(void *));

#include "../../../extensions/plugins/pixel_merge/link.c"

/* ---- simulated card ---- */

enum { FILES=24, FS_MISSING=0x043a0084, FS_ERROR=0x043a0001 };
static struct { char name[64]; unsigned char *data; unsigned size,high; int used; } files[FILES];
static const char *unreadable;          /* a path whose open fails with an error */
static void (*during_read)(void);       /* what happens while the big file is read */
static int fail_write,fail_rename,fail_delete,big_deletes;

static int find_file(const char *name)
{
    for (int i=0;i<FILES;++i) if (files[i].used && !strcmp(files[i].name,name)) return i;
    return -1;
}
static int make_file(const char *name)
{
    for (int i=0;i<FILES;++i) if (!files[i].used) {
        files[i].used=1; files[i].size=files[i].high=0; files[i].data=0;
        snprintf(files[i].name,sizeof(files[i].name),"%s",name);
        return i;
    }
    abort();
}
static void drop_file(int i) { free(files[i].data); files[i].data=0; files[i].used=0; }
static void put_file(const char *name,unsigned size,unsigned seed)
{
    int i=find_file(name);
    if (i>=0) drop_file(i);
    i=make_file(name);
    files[i].data=malloc(size ? size : 1);
    for (unsigned n=0;n<size;++n) { seed=seed*1103515245u+12345u; files[i].data[n]=(unsigned char)(seed>>16); }
    files[i].size=size;
}

static const char *opening[FILES];
static unsigned position[FILES];
static void f_init(z72_u32 *file,const char *path) { opening[0]=path; (void)file; }
static z72_u32 f_open(z72_u32 *file,z72_u32 mode,z72_u32 flags)
{
    (void)mode; (void)flags;
    if (unreadable && !strcmp(opening[0],unreadable)) return FS_ERROR;
    int i=find_file(opening[0]);
    if (i<0) return FS_MISSING;
    file[0]=(z72_u32)i; file[6]=files[i].size; file[7]=files[i].high; position[i]=0;
    return FS_OK;
}
static z72_u32 f_close(z72_u32 *file) { (void)file; return FS_OK; }
struct io_request { z72_u32 kind; void *buffer; z72_u32 capacity; };
static z72_u32 f_read(z72_u32 *file,void *request,z72_u32 size,z72_u32 *actual)
{
    int i=(int)file[0];
    unsigned left=files[i].size-position[i],count=size<left ? size : left;
    memcpy(((struct io_request *)request)->buffer,files[i].data+position[i],count);
    position[i]+=count; *actual=count;
    if (during_read && strstr(files[i].name,"Synthesis")) during_read();
    return FS_OK;
}
int nx_seek(z72_u32 *file,z72_u32 offset)
{
    int i=(int)file[0];
    if (offset>files[i].size) return 0;
    position[i]=offset;
    return 1;
}
int nx_read(z72_u32 *file,z72_u32 offset,void *data,z72_u32 bytes)
{
    int i=(int)file[0];
    if (offset>files[i].size || bytes>files[i].size-offset) return 0;
    memcpy(data,files[i].data+offset,bytes);
    return 1;
}
static int f_create(const char *path,z72_u32 flags) { (void)flags; return make_file(path); }
static z72_u32 f_write(int handle,void *request,z72_u32 bytes,z72_u32 *actual)
{
    if (fail_write) return 1;
    files[handle].data=malloc(bytes);
    memcpy(files[handle].data,((struct io_request *)request)->buffer,bytes);
    files[handle].size=bytes; *actual=bytes;
    return 0;
}
static z72_u32 f_end(int handle) { (void)handle; return 0; }
static z72_u32 f_delete(const char *path)
{
    if (strstr(path,"Synthesis")) { ++big_deletes; if (fail_delete) return 1; }
    int i=find_file(path);
    if (i<0) return 1;
    drop_file(i);
    return 0;
}
static z72_u32 f_rename(const char *from,const char *to)
{
    int i=find_file(from);
    if (fail_rename || i<0 || find_file(to)>=0) return 1;
    snprintf(files[i].name,sizeof(files[i].name),"%s",to);
    return 0;
}

/* ---- simulated DCF catalogue ---- */

enum { ENTRIES=400 };
static struct entry { z72_u32 id,time,size,high; int used,protected,error; } catalogue[ENTRIES];
static struct entry *find_entry(z72_u32 id)
{
    for (int i=0;i<ENTRIES;++i) if (catalogue[i].used && catalogue[i].id==id) return &catalogue[i];
    return 0;
}
static struct entry *add_entry(z72_u32 id)
{
    for (int i=0;i<ENTRIES;++i) if (!catalogue[i].used) {
        catalogue[i]=(struct entry){id,0x5a210001u+id,123456u+(id&0xffff),0,1,0,0};
        return &catalogue[i];
    }
    abort();
}
static z72_u32 f_catalogue(z72_u32 id,void *out,z72_u32 *physical)
{
    struct {
        z72_u32 id,name;
        unsigned char capacity,attributes;
        unsigned short date[3];
        z72_u32 size,high,tail[10];
    } *e=out;
    struct entry *found=find_entry(id);
    if (!found) return 0x043a0084u;
    if (found->error) return 0x043a0001u;
    e->id=id; e->attributes=(unsigned char)found->protected;
    e->date[0]=(unsigned short)found->time; e->date[1]=(unsigned short)(found->time>>16);
    e->size=found->size; e->high=found->high; *physical=1;
    return 0x043a0080u;
}
static void f_cache(const void *p,z72_u32 size) { (void)p; (void)size; }

static void *fake_call(unsigned address)
{
    switch (address) {
    case 0x1034f9edu: case 0x1034fa29u: return (void *)f_cache;
    case 0x104d3c01u: return (void *)f_init;
    case 0x104d3c05u: return (void *)f_open;
    case 0x104d3c91u: return (void *)f_close;
    case 0x104d3d83u: return (void *)f_read;
    case 0x105beb2bu: return (void *)f_create;
    case 0x105bea79u: return (void *)f_write;
    case 0x105be9ddu: return (void *)f_end;
    case 0x105beb81u: return (void *)f_delete;
    case 0x105beb5bu: return (void *)f_rename;
    case 0x105072efu: return (void *)f_catalogue;
    default: fprintf(stderr,"unexpected firmware call %08x\n",address); exit(2);
    }
}

/* ---- simulated camera services ---- */

static char module_drive='B',ready_letter[2]={'A','B'};
static int power_off,merging,watch_ready=1;
static z72_u32 handles[2],generation[2];

char extension_settings_module_drive(void) { return module_drive; }
int extension_settings_directory_ready(char drive) { return drive!=0; }
char *extension_settings_path(char path[Z72_SETTINGS_PATH_BYTES],const char *name,const char suffix[3])
{
    snprintf(path,Z72_SETTINGS_PATH_BYTES,"%c:\\EXTENSIONS\\%s.%.3s",module_drive,name,suffix);
    return path+14;
}
static char link_ready_drive(unsigned card) { return ready_letter[card]; }
static int link_powering_off(void) { return power_off; }
static int link_merge_active(void) { return merging; }
static void link_sleep(unsigned milliseconds) { (void)milliseconds; }
static int workers;
static int link_start_task(void (*worker)(void *)) { (void)worker; ++workers; return 1; }
/* The importer has its own test (test_merge_import.c). */
void merge_import_step(void) {}
void merge_import_touch(z72_u32 event) { (void)event; }
void merge_import_collect(struct z72_diagnostic_log *log) { (void)log; }
static enum z72_inline_result watch_gives=Z72_INLINE_READY;
enum z72_inline_result z72_card_watch_install(void) { return watch_gives; }
int z72_card_watch_ready(void) { return watch_ready; }
z72_u32 z72_card_handle(z72_u32 card) { return handles[card]; }
z72_u32 z72_card_generation(z72_u32 card) { return generation[card]; }
static z72_u32 last_links;
void z72_diagnostics_u32(struct z72_diagnostic_log *log,const char *key,z72_u32 value)
{
    (void)log;
    if (!strcmp(key,"links")) last_links=value;
}

/* ---- scenarios ---- */

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("FAIL line %d (%s): %s\n",__LINE__,scenario,#x); } } while (0)
static const char *scenario="";

#define ID(card,number) (((z72_u32)(card)<<29)|(100u<<19)|((z72_u32)(number)<<5))
#define PROXY ID(1,42)
#define BIG "B:\\Synthesis\\PS007567.NEFX"
#define IDX "B:\\EXTENSIONS\\MLINK.IDX"
#define BAK "B:\\EXTENSIONS\\MLINK.BAK"
enum { BIG_SIZE=700000 };

static void forget_ram(void)
{
    memset(table,0,sizeof(table)); memset(ring,0,sizeof(ring)); memset(&pending,0,sizeof(pending));
    memset(buffers,0,sizeof(buffers));
    links=changes=owed=head=tail=table_lock=card_lock=ready=busy=active_bank=0;
    deleted=kept=dropped=0;
}
static void reboot(void) { forget_ram(); load_index(); }

static void reset(const char *name)
{
    scenario=name;
    for (int i=0;i<FILES;++i) if (files[i].used) drop_file(i);
    memset(catalogue,0,sizeof(catalogue));
    unreadable=0; during_read=0; fail_write=fail_rename=fail_delete=big_deletes=0;
    module_drive='B'; ready_letter[0]='A'; ready_letter[1]='B';
    power_off=merging=0; watch_ready=1;
    handles[0]=0x1000; handles[1]=0x2000; generation[0]=3; generation[1]=7;
    reboot();
}

static u32 find_link(z72_u32 proxy)
{
    u32 i=0;
    while (i<links && table[i].proxy!=proxy) ++i;
    return i;
}

static int link_one(z72_u32 proxy,const char *path)
{
    struct merge_big_file file;
    if (!find_entry(proxy)) add_entry(proxy);
    return merge_big_file_identify(path,&file) && merge_link_add(proxy,&file);
}
static void standard(const char *name)
{
    reset(name);
    put_file(BIG,BIG_SIZE,1);
    CHECK(link_one(PROXY,BIG));
}
static void remove_entry(z72_u32 id) { struct entry *e=find_entry(id); if (e) e->used=0; }
static void run(void) { for (int i=0;i<200;++i) link_step(); }
/* A stock delete of id with the given result. */
static void stock_delete(z72_u32 id,int cascade,z72_u32 result)
{
    z72_u32 token=link_before(id,1,(z72_u32)cascade);
    if (!result) remove_entry(id);
    link_after(token,result);
}
static int big(void) { return find_file(BIG)>=0; }
static void expect_kept(void) { run(); CHECK(big()); CHECK(!big_deletes); }

static void test_baseline(void)
{
    standard("baseline");
    CHECK(find_file(IDX)>=0 || find_file(BAK)>=0);
    stock_delete(PROXY,1,0);
    CHECK(big());               /* never from the playback task */
    run();
    CHECK(!big()); CHECK(big_deletes==1); CHECK(deleted==1); CHECK(!links);
    reboot();
    CHECK(!links);              /* the removal was persisted */

    standard("after reboot");
    reboot();
    CHECK(links==1);
    stock_delete(PROXY,1,0); run();
    CHECK(!big());

    standard("card A");
    put_file("A:\\Synthesis\\PS000001.TIF",300,5);
    CHECK(link_one(ID(0,7),"A:\\Synthesis\\PS000001.TIF"));
    stock_delete(ID(0,7),1,0); run();
    CHECK(find_file("A:\\Synthesis\\PS000001.TIF")<0); CHECK(big());
    static const unsigned sizes[]={1,4096,0x10000,0x10001,0x40000};
    for (unsigned i=0;i<sizeof(sizes)/sizeof(*sizes);++i) {
        reset("sizes");
        put_file(BIG,sizes[i],i+1);
        CHECK(link_one(PROXY,BIG));
        stock_delete(PROXY,1,0); run();
        CHECK(!big());
    }
}

static void test_copy_mismatch(void)
{
    standard("same number on the other card");
    add_entry(ID(0,42));
    find_entry(ID(0,42))->time=find_entry(PROXY)->time; find_entry(ID(0,42))->size=find_entry(PROXY)->size;
    stock_delete(ID(0,42),1,0); expect_kept(); CHECK(links==1);
    standard("other id");
    add_entry(ID(1,43));
    find_entry(ID(1,43))->time=find_entry(PROXY)->time; find_entry(ID(1,43))->size=find_entry(PROXY)->size;
    stock_delete(ID(1,43),1,0); expect_kept();
    standard("NEF of the same number");
    add_entry(PROXY|1u);
    stock_delete(PROXY|1u,1,0); expect_kept(); CHECK(links==1);

    standard("seconds"); find_entry(PROXY)->time^=1u<<16; stock_delete(PROXY,1,0); expect_kept();
    standard("minutes"); find_entry(PROXY)->time^=1u<<21; stock_delete(PROXY,1,0); expect_kept();
    /* The camera's time zone changed, by hours or by 15 or 45 minutes. */
    standard("hours"); find_entry(PROXY)->time^=5u<<27; stock_delete(PROXY,1,0); run(); CHECK(!big());
    standard("quarter hours");
    z72_u32 *stamp=&find_entry(PROXY)->time,minute=(*stamp>>21)&63u;
    *stamp=(*stamp&~(63u<<21))|(minute>=45 ? minute-45 : minute+15)<<21;
    stock_delete(PROXY,1,0); run(); CHECK(!big());
    standard("size"); find_entry(PROXY)->size+=1; stock_delete(PROXY,1,0); expect_kept();
    standard("high"); find_entry(PROXY)->high=1; stock_delete(PROXY,1,0); expect_kept();
    standard("protected"); find_entry(PROXY)->protected=1; stock_delete(PROXY,1,0); expect_kept();
    standard("catalogue error"); find_entry(PROXY)->error=1; stock_delete(PROXY,1,0); expect_kept();

    standard("locked result"); stock_delete(PROXY,1,0x20); expect_kept(); CHECK(links==1);
    standard("protected result"); stock_delete(PROXY,1,0x0b); expect_kept();
    standard("nonzero result, file gone");
    z72_u32 token=link_before(PROXY,1,1);
    remove_entry(PROXY);
    link_after(token,1); expect_kept();

    standard("copy still present");
    token=link_before(PROXY,1,1);
    link_after(token,0); expect_kept(); CHECK(links==1);
    standard("partner present");
    token=link_before(PROXY,1,1);
    remove_entry(PROXY); add_entry(PROXY|1u);
    link_after(token,0); expect_kept();
    standard("unknown after the delete");
    token=link_before(PROXY,1,1);
    find_entry(PROXY)->error=1;
    link_after(token,0); expect_kept();
    standard("partner unknown");
    token=link_before(PROXY,1,1);
    remove_entry(PROXY); add_entry(PROXY|1u)->error=1;
    link_after(token,0); expect_kept();
    standard("copy back before the worker runs");
    stock_delete(PROXY,1,0); add_entry(PROXY); expect_kept();
    standard("partner appears before the worker runs");
    stock_delete(PROXY,1,0); add_entry(PROXY|1u); expect_kept();

    standard("non-cascading site");
    stock_delete(PROXY,0,0); expect_kept(); CHECK(!links);

    /* A record with flag bits in the ID is never made or matched. */
    reset("low id bits");
    put_file(BIG,BIG_SIZE,1);
    CHECK(!link_one(PROXY|16u,BIG));
    CHECK(!link_one(PROXY|1u,BIG));
    CHECK(!link_one(ID(1,42)&~(0x3ffu<<19),BIG));
}

static void test_cards(void)
{
    z72_u32 token;
    standard("swap between before and after");
    token=link_before(PROXY,1,1); remove_entry(PROXY); ++generation[1];
    link_after(token,0); CHECK(links==1); expect_kept();
    standard("handle between before and after");
    token=link_before(PROXY,1,1); remove_entry(PROXY); handles[1]=0x2004;
    link_after(token,0); expect_kept();
    standard("swap before the worker");
    stock_delete(PROXY,1,0); ++generation[1]; expect_kept();
    standard("handle before the worker");
    stock_delete(PROXY,1,0); handles[1]=0x2004; expect_kept();
    standard("no card handle");
    handles[1]=0; stock_delete(PROXY,1,0); expect_kept();
    standard("drive not ready at the delete");
    ready_letter[1]=0; token=link_before(PROXY,1,1); ready_letter[1]='B';
    remove_entry(PROXY); link_after(token,0); expect_kept();
    standard("drive not ready for the worker");
    stock_delete(PROXY,1,0); ready_letter[1]=0; expect_kept();
    standard("card watch missing");
    watch_ready=0; stock_delete(PROXY,1,0); expect_kept();
}

static void start_merge(void) { merging=1; }
static void cut_power(void) { power_off=1; }
static void swap_card(void) { ++generation[1]; }

static void test_big_file(void)
{
    static void (*const events[])(void)={start_merge,cut_power,swap_card};
    for (unsigned n=0;n<sizeof(events)/sizeof(*events);++n) {
        standard("event during the check");
        stock_delete(PROXY,1,0);
        during_read=events[n];
        link_step();
        CHECK(big()); CHECK(!big_deletes); CHECK(kept==1); CHECK(!busy);
    }

    standard("big size");
    stock_delete(PROXY,1,0);
    files[find_file(BIG)].size-=1; expect_kept(); CHECK(kept==1);
    /* A blank file: every block read is the same after it grows. */
    reset("size only");
    put_file(BIG,BIG_SIZE,1);
    int i=find_file(BIG);
    memset(files[i].data,0,BIG_SIZE);
    CHECK(link_one(PROXY,BIG));
    stock_delete(PROXY,1,0);
    i=find_file(BIG);
    files[i].data=realloc(files[i].data,BIG_SIZE+4); memset(files[i].data+BIG_SIZE,0,4); files[i].size+=4;
    expect_kept();
    /* The tail of adopt.c on a DNG is no change; anything else that grew is. */
    static const struct { const char *name,*path; unsigned char root[4]; int deleted; } grown[]={
        {"DNG with a tail","B:\\Synthesis\\PS000001.DNG",{8,0,0,0},1},
        {"DNG with its new directory","B:\\Synthesis\\PS000001.DNG",{0x00,0xb0,0x0a,0},1},
        {"DNG with another directory","B:\\Synthesis\\PS000001.DNG",{0x10,0,0,0},0},
        {"TIF with a tail","B:\\Synthesis\\PS000001.TIF",{8,0,0,0},1},
        {"TIF with another directory","B:\\Synthesis\\PS000001.TIF",{0x00,0xb0,0x0a,0},0},
        {"NEFX with a tail","B:\\Synthesis\\PS000001.NEFX",{8,0,0,0},1},
        {"JPEG with a tail","B:\\Synthesis\\PS000001.JPG",{8,0,0,0},0},
    };
    for (unsigned n=0;n<sizeof(grown)/sizeof(*grown);++n) {
        static const unsigned char head[8]={'I','I',42,0,8,0,0,0};
        reset(grown[n].name);
        put_file(grown[n].path,BIG_SIZE,1);
        i=find_file(grown[n].path);
        memcpy(files[i].data,head,8);
        CHECK(link_one(PROXY,grown[n].path));
        files[i].data=realloc(files[i].data,BIG_SIZE+90000);
        memset(files[i].data+BIG_SIZE,0,90000);
        memcpy(files[i].data+4,grown[n].root,4);
        files[i].size+=90000;
        stock_delete(PROXY,1,0);
        run();
        CHECK((find_file(grown[n].path)<0)==grown[n].deleted);
    }
    /* The view of a TIF or NEFX counts as the header bytes that adopt.c saved in the tail. */
    static const struct { const char *path; unsigned at; } views[]={
        {"B:\\Synthesis\\PS000001.TIF",1008},{"B:\\Synthesis\\PS000001.NEFX",8}};
    for (unsigned n=0;n<8;++n) {
        const unsigned at=views[n&1].at,base=(BIG_SIZE+511)&~511u;
        reset("view");
        put_file(views[n&1].path,BIG_SIZE,1);
        i=find_file(views[n&1].path);
        memcpy(files[i].data,"II*\0\10\0\0\0",8);
        CHECK(link_one(PROXY,views[n&1].path));
        files[i].data=realloc(files[i].data,base+90000);
        memset(files[i].data+BIG_SIZE,0,base-BIG_SIZE+90000);
        memcpy(files[i].data+base+2032,files[i].data+at,16);
        unsigned mark[4]={0x5632375a,0x31574549,base+100,~(base+100)};
        if (n>>1==1) { mark[2]=base+2048; mark[3]=~mark[2]; }    /* not in the directories */
        if (n>>1==2) files[i].data[base+2040]^=1;                /* other bytes saved */
        if (n>>1==3) mark[3]=mark[2]=0;                             /* half written: the same */
        memcpy(files[i].data+at,mark,16);
        files[i].size=base+90000;
        stock_delete(PROXY,1,0);
        run();
        CHECK((find_file(views[n&1].path)<0)==(n>>1==0 || n>>1==3));
    }
    standard("big high"); stock_delete(PROXY,1,0); files[find_file(BIG)].high=1; expect_kept();
    standard("empty"); stock_delete(PROXY,1,0); files[find_file(BIG)].size=0; expect_kept();
    standard("missing"); stock_delete(PROXY,1,0); drop_file(find_file(BIG)); run(); CHECK(!big_deletes);
    standard("open error"); stock_delete(PROXY,1,0); unreadable=BIG; expect_kept();

    static const unsigned at[]={0,0xffff,BIG_SIZE/4,BIG_SIZE/2+100,BIG_SIZE/4*3+0xfffc,BIG_SIZE-0x10000,BIG_SIZE-1};
    for (unsigned n=0;n<sizeof(at)/sizeof(*at);++n) {
        standard("hash");
        stock_delete(PROXY,1,0);
        files[find_file(BIG)].data[at[n]]^=1;
        expect_kept();
    }
    standard("delete fails");
    fail_delete=1; stock_delete(PROXY,1,0); run();
    CHECK(big_deletes==1); fail_delete=0; run(); reboot(); run();
    CHECK(big()); CHECK(big_deletes==1);     /* never retried */
}

static void test_paths(void)
{
    static const char *const bad[]={
        "C:\\Synthesis\\PS007567.NEFX","B:\\DCIM\\100NZ7_2\\PS007567.JPG","B:\\Synthesis\\DSC_0001.NEF",
        "B:\\Synthesis\\PS00756.NEFX","B:\\Synthesis\\PS0075670.TIF","B:\\Synthesis\\PS00756A.TIF",
        "B:\\Synthesis\\PS007567.NEF","B:\\Synthesis\\PS007567.TIFF","B:\\Synthesis\\PS007567.TMP",
        "B:\\Synthesis\\PS007567.JPGX","B:\\Synthesis\\..\\PS007567.TIF","B:\\Synthesis2\\PS007567.TIF",
        "B:/Synthesis/PS007567.TIF","b:\\Synthesis\\PS007567.TIF",""
    };
    for (unsigned i=0;i<sizeof(bad)/sizeof(*bad);++i) {
        CHECK(!link_path(bad[i]));
        reset("bad path");
        put_file(bad[i],1000,1);
        add_entry(PROXY);
        struct merge_big_file file;
        CHECK(!merge_big_file_identify(bad[i],&file));
    }
    CHECK(link_path("A:\\Synthesis\\PS999999.DNG")); CHECK(link_path("B:\\Synthesis\\PS000000.JPG"));

    /* A bad path that reached the worker is still refused. */
    standard("tampered ring");
    stock_delete(PROXY,1,0);
    put_file("B:\\Synthesis\\DSC_0001.NEF",BIG_SIZE,1);
    strcpy(ring[0].record.file.path,"B:\\Synthesis\\DSC_0001.NEF");
    run(); CHECK(find_file("B:\\Synthesis\\DSC_0001.NEF")>=0); CHECK(!big_deletes);

    reset("big file on the other card");
    put_file("A:\\Synthesis\\PS000001.TIF",1000,1);
    CHECK(!link_one(PROXY,"A:\\Synthesis\\PS000001.TIF"));
    standard("ring card letter");
    stock_delete(PROXY,1,0);
    put_file("A:\\Synthesis\\PS007567.NEFX",BIG_SIZE,1);
    ring[0].record.file.path[0]='A';
    run(); CHECK(find_file("A:\\Synthesis\\PS007567.NEFX")>=0); CHECK(!big_deletes);
}

static void test_purge(void)
{
    standard("re-merge with an identical file");
    CHECK(merge_link_forget(BIG));
    CHECK(!links);
    put_file(BIG,BIG_SIZE,1);
    stock_delete(PROXY,1,0); expect_kept();

    standard("purge reaches both banks");
    add_entry(ID(1,50));
    put_file("B:\\Synthesis\\PS000002.DNG",5000,2);
    CHECK(link_one(ID(1,50),"B:\\Synthesis\\PS000002.DNG"));
    CHECK(merge_link_forget(BIG));
    int first=find_file(IDX),second=find_file(BAK);
    CHECK(first>=0 && second>=0);
    if (first>=0 && second>=0) {
        struct link_index *a=(void *)files[first].data,*b=(void *)files[second].data;
        CHECK(a->count==1 && b->count==1);
    }
    CHECK(links==1);            /* other names are kept */
    reboot(); CHECK(links==1);
    stock_delete(PROXY,1,0); expect_kept();

    standard("purge between before and after");
    z72_u32 token=link_before(PROXY,1,1);
    CHECK(merge_link_forget(BIG));
    remove_entry(PROXY); link_after(token,0); expect_kept();

    standard("purge of a queued delete");
    stock_delete(PROXY,1,0);
    CHECK(merge_link_forget(BIG));
    expect_kept();

    standard("purge cannot be written");
    fail_write=1;
    CHECK(!merge_link_forget(BIG));
    CHECK(!links);
    fail_write=0; run();
    CHECK(!owed); reboot(); CHECK(!links);

    standard("same copy linked again");
    put_file("B:\\Synthesis\\PS000002.DNG",5000,2);
    CHECK(link_one(PROXY,"B:\\Synthesis\\PS000002.DNG"));
    CHECK(links==1);
    stock_delete(PROXY,1,0); run();
    CHECK(big()); CHECK(find_file("B:\\Synthesis\\PS000002.DNG")<0);
}

/* Two data cards in one slot whose photos have the same DCF number. */
static void test_two_cards(void)
{
    static const char other[]="B:\\Synthesis\\PS000009.JPG";
    for (int order=0;order<2;++order) {
        standard("two cards, one number");
        const struct entry first=*find_entry(PROXY);
        ++generation[1];
        struct entry *e=find_entry(PROXY);
        e->time^=9u<<16; e->size+=77;
        const struct entry second=*e;
        put_file(other,5000,2);
        CHECK(link_one(PROXY,other)); CHECK(links==2);
        CHECK(merge_link_present(other)==1); CHECK(merge_link_present(BIG)==-2);
        *e=order ? second : first;
        CHECK(merge_link_present(order ? other : BIG)==1);
        reboot();
        stock_delete(PROXY,1,0); run();
        CHECK(big()==order); CHECK((find_file(other)>=0)==!order); CHECK(links==1);
    }

    standard("a merge on this card keeps the link of another card");
    remove_entry(PROXY); drop_file(find_file(BIG));
    CHECK(merge_link_forget(BIG)); CHECK(links==1);

    standard("full table of files that are gone");
    for (links=1;links<LINK_CAPACITY;++links) {
        table[links]=table[0];
        table[links].proxy=ID(1,1000+links);
        memcpy(table[links].file.path+13,"PS100000",8);
        if (links==5) add_entry(table[links].proxy)->time=table[links].time;
    }
    put_file("B:\\Synthesis\\PS100000.NEFX",100,1);
    CHECK(!merge_link_make_room()); CHECK(links==LINK_CAPACITY);
    unreadable="B:\\Synthesis\\PS100000.NEFX";
    CHECK(!merge_link_make_room());
    unreadable=0; drop_file(find_file("B:\\Synthesis\\PS100000.NEFX"));
    ready_letter[1]=0; CHECK(!merge_link_make_room()); ready_letter[1]='B';
    CHECK(merge_link_make_room()); CHECK(links==2); CHECK(!owed);
    reboot(); CHECK(links==2);
}

static void test_index(void)
{
    standard("both banks corrupt");
    CHECK(link_one(PROXY,BIG));
    CHECK(find_file(IDX)>=0 && find_file(BAK)>=0);
    files[find_file(IDX)].data[20]^=1; files[find_file(BAK)].data[20]^=1;
    reboot(); CHECK(!links); stock_delete(PROXY,1,0); expect_kept();

    standard("truncated");
    int i=find_file(IDX);
    if (i<0) i=find_file(BAK);
    files[i].size-=4;
    reboot(); CHECK(!links); CHECK(ready); stock_delete(PROXY,1,0); expect_kept();

    standard("truncated over stale data");
    i=find_file(IDX);
    if (i<0) i=find_file(BAK);
    static struct link_buffer stale;
    const char *name=files[i].name;
    CHECK(read_bank(name,&stale)==1);
    files[i].size-=4;
    CHECK(read_bank(name,&stale)==-2); CHECK(!stale.data.generation);

    standard("unrelated file");
    put_file(IDX,100,9);
    reboot(); CHECK(!ready); stock_delete(PROXY,1,0); expect_kept();
    CHECK(!merge_link_add(PROXY,&(struct merge_big_file){BIG,BIG_SIZE,0,1}));

    standard("unreadable newer bank");
    CHECK(link_one(PROXY,BIG));
    unreadable=BAK; reboot(); CHECK(!ready && !links);
    unreadable=IDX; reboot(); CHECK(!ready && !links);
    CHECK(!merge_link_forget(BIG));

    standard("damaged bank, good other");
    CHECK(link_one(PROXY,BIG));
    files[find_file(IDX)].data[20]^=1;
    reboot(); CHECK(links==1);

    /* A valid checksum over a record that may not be followed. */
    for (int field=0;field<9;++field) {
        standard("forged record");
        for (int bank=0;bank<2;++bank) {
            i=find_file(bank ? BAK : IDX);
            if (i<0) continue;
            struct link_index *data=(void *)files[i].data;
            struct link_record *r=&data->records[0];
            if (field==0) r->proxy|=16u;
            if (field==1) r->time=0;
            if (field==2) r->size=r->high=0;
            if (field==3) memcpy(r->file.path+13,"XX",2);
            if (field==4) r->file.path[0]='A';
            if (field==5) r->file.size=0;
            if (field==6) r->file.high=1;
            if (field==7) r->proxy&=0x1fffffffu|(1u<<29),r->proxy&=~(0x3ffu<<19);
            if (field==8) { data->count=0; data->hash=checksum(data); continue; }
            data->hash=checksum(data);
        }
        reboot();
        CHECK(!links);
    }

    standard("no module drive");
    module_drive=0; reboot(); CHECK(!ready);
    stock_delete(PROXY,1,0); module_drive='B'; expect_kept();

    reset("add cannot be written");
    put_file(BIG,BIG_SIZE,1);
    fail_write=1;
    CHECK(!link_one(PROXY,BIG)); CHECK(!links);
    fail_write=0; stock_delete(PROXY,1,0); expect_kept();
    reboot(); CHECK(!links);
    reset("rename fails");
    put_file(BIG,BIG_SIZE,1);
    fail_rename=1;
    CHECK(!link_one(PROXY,BIG)); CHECK(!links); CHECK(find_file(IDX)<0 && find_file(BAK)<0);

    reset("copy unknown to the catalogue");
    put_file(BIG,BIG_SIZE,1);
    struct merge_big_file file;
    CHECK(merge_big_file_identify(BIG,&file));
    CHECK(!merge_link_add(PROXY,&file)); CHECK(!links);

    standard("persisted before the delete");
    stock_delete(PROXY,1,0);
    CHECK(owed);
    link_step();
    CHECK(!owed); CHECK(!big());
}

static void test_capacity(void)
{
    reset("full table");
    put_file(BIG,100,1);
    put_file("B:\\Synthesis\\PS000002.DNG",100,2);
    CHECK(link_one(PROXY,BIG));
    for (unsigned i=0;i<LINK_CAPACITY;++i) CHECK(link_one(ID(1,100+i),"B:\\Synthesis\\PS000002.DNG"));
    CHECK(links==LINK_CAPACITY);
    merge_link_collect(0); CHECK(last_links==LINK_CAPACITY);
    reboot(); CHECK(links==LINK_CAPACITY);
    stock_delete(PROXY,1,0); expect_kept();             /* the oldest left */
    CHECK(find_link(ID(1,100))<links);

    reset("full ring");
    put_file(BIG,100,1);
    for (unsigned i=0;i<LINK_CAPACITY;++i) CHECK(link_one(ID(1,100+i),BIG));
    for (unsigned i=0;i<LINK_CAPACITY;++i) stock_delete(ID(1,100+i),1,0);
    CHECK(head-tail==LINK_RING); CHECK(!dropped);
    put_file("B:\\Synthesis\\PS000002.DNG",100,2);
    CHECK(link_one(PROXY,"B:\\Synthesis\\PS000002.DNG"));
    stock_delete(PROXY,1,0);
    CHECK(dropped==1); CHECK(head-tail==LINK_RING);
    run();
    CHECK(find_file("B:\\Synthesis\\PS000002.DNG")>=0); CHECK(!big());
}

static void test_worker(void)
{
    standard("merge writing");
    merging=1; stock_delete(PROXY,1,0); run();
    CHECK(big()); CHECK(!busy); CHECK(!merge_link_busy()); CHECK(head-tail==1);
    merging=0; run(); CHECK(!big());

    standard("power off");
    stock_delete(PROXY,1,0); power_off=1; expect_kept(); CHECK(owed); CHECK(head-tail==1);

    standard("busy flag");
    busy=1; CHECK(merge_link_busy()); busy=0;
}

/* The camera may go straight to the menu: no live view is needed to start. */
static void test_start(void)
{
    reset("start");
    CHECK(z72_merge_link.install_hooks==merge_link_start);
    CHECK(z72_merge_link.update_live==merge_link_start);
    started=0; workers=0; watch_gives=Z72_INLINE_BUSY;
    merge_link_start(); CHECK(!workers);
    watch_gives=Z72_INLINE_READY;
    merge_link_start(); CHECK(workers==1);
    merge_link_start(); CHECK(workers==1); CHECK(started==2);
}

int main(void)
{
    test_start();
    test_baseline();
    test_copy_mismatch();
    test_cards();
    test_big_file();
    test_paths();
    test_purge();
    test_two_cards();
    test_index();
    test_capacity();
    test_worker();
    for (int i=0;i<FILES;++i) if (files[i].used) drop_file(i);
    printf("test_merge_link: %s (%d failures)\n",failures ? "FAIL" : "OK",failures);
    return failures!=0;
}
