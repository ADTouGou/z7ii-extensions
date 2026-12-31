/* SPDX-License-Identifier: MIT */
/*
 * test_merge_import: the rules of the import of merged files that are already on the card
 * (extensions/plugins/pixel_merge/import.c with link.c, compiled from there) on a simulated
 * card, directory and catalogue. The file reader and the photo writer are stand-ins: they
 * have their own tests (test_merged_file.c, the card simulator).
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
static int link_merge_waiting(void);
static void link_sleep(unsigned milliseconds);
static int link_start_task(void (*worker)(void *));

#define MERGE_IMPORT_PLATFORM
static unsigned import_camera_busy(void);
enum { IMPORT_USB_HOST=1 };
static unsigned import_usb_state(void);
static void import_stay_awake(void);

#include "../../../extensions/plugins/pixel_merge/link.c"
#include "../../../extensions/plugins/pixel_merge/import.c"

/* ---- simulated card ---- */

enum { FILES=200, FS_MISSING=0x043a0084, FS_ERROR=0x043a0001 };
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

/* adopt.c has its own tests on the card simulator (adopt_e2e.py): here it stays off, or
 * gives the result of the test. */
static int adopt_on,adopt_calls,adopt_held;
static unsigned adopt_gives;
int merge_adopt_ready(void) { return adopt_on; }
unsigned merge_adopt(const char *path,const struct merge_picture *(*parse)(const char *path),
                     int (*stop)(void))
{
    (void)parse; (void)stop;
    ++adopt_calls;
    adopt_held+=merge_link_busy()!=0;
    if (adopt_gives==ADOPT_DONE) { merge_link_forget(path); drop_file(find_file(path)); }
    return adopt_gives;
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

static void *list_exists(void);
static void *list_native(void);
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
    case 0x104d3ef1u: return (void *)list_exists();
    case 0x104d3e93u: return (void *)list_native();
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
static int link_merge_waiting(void) { return merging; }
static void (*on_sleep)(void);
static void link_sleep(unsigned milliseconds) { if (on_sleep && milliseconds==250) on_sleep(); }
static int link_start_task(void (*worker)(void *)) { (void)worker; return 1; }
enum z72_inline_result z72_card_watch_install(void) { return Z72_INLINE_READY; }
int z72_card_watch_ready(void) { return watch_ready; }
z72_u32 z72_card_handle(z72_u32 card) { return handles[card]; }
z72_u32 z72_card_generation(z72_u32 card) { return generation[card]; }
static struct { char key[24]; z72_u32 value; } log_values[32];
static char log_failure[16];
void z72_diagnostics_u32(struct z72_diagnostic_log *log,const char *key,z72_u32 value)
{
    (void)log;
    for (int i=0;i<32;++i) if (!log_values[i].key[0] || !strcmp(log_values[i].key,key)) {
        snprintf(log_values[i].key,sizeof(log_values[i].key),"%s",key);
        log_values[i].value=value;
        return;
    }
}
void z72_diagnostics_text(struct z72_diagnostic_log *log,const char *key,const char *text)
{
    (void)log;
    if (!strcmp(key,"import_failure")) snprintf(log_failure,sizeof(log_failure),"%s",text);
}
static z72_u32 logged(const char *key)
{
    merge_import_collect(0);
    for (int i=0;i<32;++i) if (!strcmp(log_values[i].key,key)) return log_values[i].value;
    return ~0u;
}


#define ID(card,number) (((z72_u32)(card)<<29)|(100u<<19)|((z72_u32)(number)<<5))

/* ---- the importer's services ---- */

static unsigned busy_reason;
static unsigned import_camera_busy(void) { return busy_reason; }
static unsigned usb,awake;
static unsigned import_usb_state(void) { return usb; }
static void import_stay_awake(void) { ++awake; }
static int encoder_wanted;
int dcf_jpeg_wanted(void) { return encoder_wanted; }

/* A file that begins with "no" is not a merge. */
static int parses;
int merged_file_parse(const struct merged_file *file,const char *path,struct merge_picture *out,
                      struct merge_metadata *data,struct merged_scratch *scratch)
{
    (void)path; (void)out; (void)data; (void)scratch;
    unsigned char start[2]={0};
    ++parses;
    if (file->size<2 || !file->read(file->context,0,start,2)) return -1;
    return memcmp(start,"no",2)!=0;
}

static unsigned publish_status,publish_stage;
static void (*during_save)(void);
static char published[200][32];
static unsigned saves,publications,next_number,held_saves;
unsigned merge_proxy_publish(const struct merge_picture *picture,int (*stop_requested)(void),
                             struct dcf_jpeg_state *out,void (*progress)(unsigned percent),
                             void (*parallel)(void (*run)(void *,unsigned),void *arg))
{
    ++saves;
    (void)parallel;
    if (progress) { progress(0); progress(50); progress(100); }
    held_saves+=merge_link_busy()!=0;
    out->stage=publish_stage;
    if (during_save) during_save();
    /* A stop that passes at once is still a stop. */
    if (stop_requested()) { busy_reason=0; encoder_wanted=0; if (stop_requested()) return PROXY_CANCELLED; }
    if (publish_status) return publish_status;
    out->id=ID((unsigned)(picture->path[0]-'A'),++next_number);
    add_entry(out->id);
    snprintf(published[publications++],sizeof(published[0]),"%s",(const char *)picture->path);
    return 0;
}

/* ---- the directory ---- */

static int list_fails,lists,ascending;
static const char *directory_of;        /* an entry that is a directory */
static z72_u32 f_exists(const char *path)
{
    for (int i=0;i<FILES;++i) if (files[i].used && !strncmp(files[i].name,path,strlen(path))) return 1;
    return 0;
}
static z72_u32 f_list(const char *path,z72_u32 mask,directory_callback callback,z72_u32 size)
{
    (void)mask; (void)size;
    ++lists;
    if (list_fails) return FS_ERROR;
    struct directory_entry entries[3];
    unsigned count=0;
    /* The order of a directory is not the order of the numbers. */
    for (int n=0;n<FILES;++n) {
        const int i=ascending ? n : FILES-1-n;
        if (!files[i].used || strncmp(files[i].name,path,strlen(path))) continue;
        const char *name=files[i].name+strlen(path);
        struct directory_entry *e=&entries[count];
        memset(e,0,sizeof(*e));
        const unsigned n=(unsigned)strlen(name);
        if (n<=12) memcpy(e->alias,name,n);
        else for (unsigned c=0;c<=n;++c) e->name[c]=(unsigned char)name[c];
        e->attributes=directory_of && !strcmp(name,directory_of) ? 0x10 : 0x20;
        if (++count==3) { callback(entries,count); count=0; }
    }
    if (count) callback(entries,count);
    return FS_MISSING;
}

static void *list_exists(void) { return (void *)f_exists; }
static void *list_native(void) { return (void *)f_list; }

/* ---- scenarios ---- */

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("FAIL line %d (%s): %s\n",__LINE__,scenario,#x); } } while (0)
static const char *scenario="";

#define SYNTHESIS "B:\\Synthesis\\"
#define IDX "B:\\EXTENSIONS\\MLINK.IDX"
#define BAK "B:\\EXTENSIONS\\MLINK.BAK"
enum { LONG=40000 };

static void put_name(const char *name)
{
    char path[64];
    snprintf(path,sizeof(path),SYNTHESIS "%s",name);
    put_file(path,3000,(unsigned)strlen(name)+name[5]*7u+name[7]);
}
static void put_merge(unsigned number)
{
    char name[24];
    snprintf(name,sizeof(name),"PS%06u.TIF",number);
    put_name(name);
}
static int has(const char *name)
{
    char path[64];
    snprintf(path,sizeof(path),SYNTHESIS "%s",name);
    return find_file(path)>=0;
}

static void forget_ram(void)
{
    /* link.c */
    memset(table,0,sizeof(table)); memset(ring,0,sizeof(ring)); memset(&pending,0,sizeof(pending));
    memset(buffers,0,sizeof(buffers));
    links=changes=owed=head=tail=table_lock=card_lock=ready=busy=active_bank=0;
    deleting=delete_count=deleted=kept=dropped=0;
    /* import.c */
    memset(cards,0,sizeof(cards)); memset(skips,0,sizeof(skips));
    looked=skip_count=delay=finished=touched=halted=tries=tried_key=cancels=0;
    found=imported=skipped=failure=camera=wanted=adopted=0;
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
    busy_reason=0; publish_status=publish_stage=0; during_save=0; directory_of=0;
    adopt_on=adopt_calls=adopt_held=0; adopt_gives=ADOPT_DONE;
    parses=list_fails=lists=0; saves=publications=next_number=held_saves=0;
    reboot();
}

/* Ticks of the link worker. */
static void ticks(unsigned count) { while (count--) { link_step(); merge_import_step(); } }
static void settle(void) { ticks(4000); }
static int ticks_to_save(void)
{
    const unsigned before=saves;
    for (int i=1;i<4000;++i) { ticks(1); if (saves!=before) return i; }
    return -1;
}
static void remove_entry(z72_u32 id) { struct entry *e=find_entry(id); if (e) e->used=0; }
static void stock_delete(z72_u32 id,z72_u32 result)
{
    z72_u32 token=link_before(id,1,1);
    if (!result) remove_entry(id);
    link_after(token,result);
}
static int order_is(unsigned at,const char *name)
{
    return at<publications && !strcmp(published[at]+13,name);
}

static void test_import(void)
{
    reset("one of each kind, lowest number first");
    static const char *const names[]={"PS000300.NEFX","PS000002.TIF","PS000120.DNG","PS000002.JPG"};
    for (unsigned i=0;i<4;++i) put_name(names[i]);
    ticks(IMPORT_SETTLE);
    CHECK(!saves);              /* the camera settles first */
    settle();
    CHECK(publications==4); CHECK(links==4); CHECK(held_saves==4); CHECK(!merge_link_busy());
    CHECK(order_is(0,"PS000002.JPG")); CHECK(order_is(1,"PS000002.TIF"));
    CHECK(order_is(2,"PS000120.DNG")); CHECK(order_is(3,"PS000300.NEFX"));
    CHECK(logged("import_found")==4); CHECK(logged("import_done")==4); CHECK(!logged("import_skipped"));
    CHECK(!logged("import_pending")); CHECK(!strcmp(log_failure,"none"));
    const int listed=lists;
    settle();
    CHECK(saves==4); CHECK(lists==listed);      /* no endless loop */
    reboot(); settle();
    CHECK(saves==4); CHECK(links==4);           /* no duplicates */
    for (unsigned i=0;i<4;++i) CHECK(has(names[i]));

    reset("more files than one listing keeps");
    for (unsigned n=1;n<=40;++n) put_merge(n*3);
    settle();
    CHECK(publications==40); CHECK(order_is(0,"PS000003.TIF")); CHECK(order_is(39,"PS000120.TIF"));
    for (unsigned i=1;i<40;++i) CHECK(strcmp(published[i-1],published[i])<0);

    for (ascending=0;ascending<2;++ascending) {
        reset("a new file behind more than one listing of linked ones");
        for (unsigned n=1;n<=IMPORT_BATCH+4;++n) put_merge(n);
        settle();
        CHECK(publications==IMPORT_BATCH+4);
        put_merge(500);
        reboot(); settle();
        CHECK(publications==IMPORT_BATCH+5); CHECK(order_is(IMPORT_BATCH+4,"PS000500.TIF"));
    }
    ascending=0;

    reset("one photo at a time, with a pause");
    put_merge(1); put_merge(2);
    CHECK(ticks_to_save()>IMPORT_SETTLE);
    CHECK(ticks_to_save()>IMPORT_PAUSE);

    reset("names");
    static const char *const others[]={"ps000001.TIF","PS000002.tif","PS00003.TIF","PS0000004.TIF",
        "PS000005.TMP","PS000006.TIFF","PS000007.TIF.bak","._PS000008.TIF","PS00000A.TIF","PSX00009.TIF",
        "PS000010_TIF","PS000011.TI","PS000012.NEF","QS000013.TIF","PT000014.TIF","PS000015.TIF"};
    for (unsigned i=0;i<sizeof(others)/sizeof(*others);++i) put_name(others[i]);
    directory_of="PS000015.TIF";
    settle();
    CHECK(!saves); CHECK(!parses); CHECK(!logged("import_skipped"));

    reset("no directory");
    settle();
    CHECK(!saves); CHECK(!lists); CHECK(!logged("import_pending"));
}

static void touch_now(void) { merge_import_touch(0x1022aa5du); during_save=0; }
static void timer_now(void) { merge_import_touch(0x103eaab7u); during_save=0; }
static void delete_other(void) { link_after(link_before(ID(0,900),1,1),0x20); during_save=0; }
static void merge_now(void) { merging=1; during_save=0; }
static void busy_now(void) { busy_reason=4; during_save=0; }
static void wanted_now(void) { encoder_wanted=1; during_save=0; }

static void test_idle(void)
{
    static const char *const reasons[]={"camera","merge","power off","watch","delete","unsaved"};
    for (unsigned r=0;r<6;++r) {
        reset(reasons[r]);
        put_merge(1);
        if (r==0) busy_reason=2;
        if (r==1) merging=1;
        if (r==2) power_off=1;
        if (r==3) watch_ready=0;
        if (r==4) link_before(ID(0,900),1,1);
        if (r==5) { fail_write=1; owed=1; }
        settle();
        CHECK(!saves); CHECK(!lists); CHECK(!parses);
        if (r==0) CHECK(logged("import_busy")==2);
        busy_reason=0; merging=0; power_off=0; watch_ready=1; fail_write=0;
        if (r==4) link_after(0,0x20);
        CHECK(ticks_to_save()>(r==0 || r==1 || r>=4 ? IMPORT_SETTLE : 0));
        CHECK(publications==1);
    }

    reset("timer callback during a save");
    put_merge(1);
    during_save=timer_now;
    CHECK(ticks_to_save()>0);
    CHECK(publications==1);

    static void (*const interrupts[])(void)={touch_now,delete_other,merge_now,busy_now,wanted_now};
    static const char *const names[]={"touch during a save","delete during a save",
                                      "merge during a save","busy during a save","screenshot during a save"};
    for (unsigned r=0;r<5;++r) {
        reset(names[r]);
        put_merge(1);
        during_save=interrupts[r];
        CHECK(ticks_to_save()>0);
        CHECK(!publications); CHECK(!links); CHECK(!merge_link_busy()); CHECK(!halted);
        merging=0; busy_reason=0;
        CHECK(ticks_to_save()>IMPORT_SETTLE);
        CHECK(publications==1); CHECK(links==1);
    }

    reset("saves that are always interrupted");
    put_merge(1);
    publish_status=PROXY_CANCELLED;
    int gap=ticks_to_save(),later=0;
    CHECK(gap>0);
    for (unsigned i=0;i<6;++i) later=ticks_to_save();
    CHECK(later>4*IMPORT_SETTLE);               /* each one waits longer */
    ticks(400000);
    CHECK(saves==IMPORT_CANCELS); CHECK(halted); CHECK(logged("import_halted")==1);
}

static void break_identity(void)
{
    add_entry(ID(1,next_number+1))->error=1;
    during_save=0;
}

static void fill_table(void)
{
    for (links=0;links<LINK_CAPACITY;++links) table[links].proxy=links+1;
    during_save=0;
}

static void test_duplicates(void)
{
    reset("a photo deleted on a computer");
    put_merge(1);
    settle();
    CHECK(publications==1);
    remove_entry(ID(1,1));
    settle();
    CHECK(publications==1);     /* only the next start looks again */
    reboot(); ticks(IMPORT_CONFIRM-1);
    CHECK(publications==1);     /* the catalogue may still be filling */
    settle();
    CHECK(publications==2); CHECK(has("PS000001.TIF"));

    reset("catalogue late after power-up");
    put_merge(1); put_merge(2);
    settle();
    CHECK(publications==2);
    struct entry *one=find_entry(ID(1,1)),*two=find_entry(ID(1,2));
    one->id=ID(1,901); two->id=ID(1,902);      /* not listed yet */
    put_merge(3);
    reboot(); ticks(IMPORT_CONFIRM/2);
    CHECK(publications==3); CHECK(order_is(2,"PS000003.TIF"));
    one->id=ID(1,1); two->id=ID(1,2);
    settle();
    CHECK(publications==3); CHECK(!logged("import_pending"));

    static const char *const cases[]={"catalogue error","rated photo","rewritten photo","reused number"};
    for (unsigned r=0;r<4;++r) {
        reset(cases[r]);
        put_merge(1);
        settle();
        struct entry *e=find_entry(ID(1,1));
        if (r==0) e->error=1;
        if (r==1) e->size+=40;
        if (r==2) e->time^=7u<<16;
        if (r==3) { e->size+=40; e->time^=7u<<16; }
        reboot(); settle();
        CHECK(publications==(r==3 ? 2u : 1u));
        if (r==0) CHECK(!strcmp((logged("import_done"),log_failure),"catalog"));
    }

    reset("full table");
    for (unsigned n=1;n<=LINK_CAPACITY+3;++n) put_merge(n);
    for (unsigned i=0;i<60;++i) settle();
    CHECK(publications==LINK_CAPACITY); CHECK(links==LINK_CAPACITY);
    CHECK(saves==LINK_CAPACITY); CHECK(!logged("import_pending"));
    CHECK(!strcmp(log_failure,"full"));
    CHECK(!strcmp((char *)table[0].file.path,SYNTHESIS "PS000001.TIF"));    /* still there */
    reboot(); settle();
    CHECK(saves==LINK_CAPACITY);

    reset("table filled by merges during the save");
    put_merge(1);
    during_save=fill_table;
    settle();
    CHECK(links==LINK_CAPACITY); CHECK(table[0].proxy==1); CHECK(halted);

    reset("unreadable index");
    put_merge(1);
    put_file(IDX,64,9);
    reboot(); settle();
    CHECK(!ready); CHECK(!saves); CHECK(!lists);

    reset("index cannot be written");
    put_merge(1); put_merge(2);
    fail_write=1;
    settle();
    CHECK(!saves); CHECK(halted); CHECK(!strcmp((logged("import_done"),log_failure),"index"));
    fail_write=0; ++generation[0]; settle();    /* a card change tries again */
    CHECK(publications==2); CHECK(!halted);

    reset("index write fails after the save");
    put_merge(1); put_merge(2);
    CHECK(ticks_to_save()>0);
    fail_write=1;
    CHECK(links==1);
    settle();
    CHECK(saves==1);            /* no second photo while the index cannot be written */
    CHECK(halted);
    fail_write=0; reboot(); settle();
    CHECK(publications==2); CHECK(links==2);

    reset("link fails after the save");
    put_merge(1); put_merge(2);
    during_save=break_identity;
    settle(); settle();
    CHECK(saves==1); CHECK(halted); CHECK(!strcmp((logged("import_done"),log_failure),"link"));
    CHECK(logged("import_skipped")==1); CHECK(!logged("import_done"));
}

static void fail_during_save(void) { fail_write=1; during_save=0; }

static void test_failures(void)
{
    reset("write of the link fails");
    put_merge(1); put_merge(2);
    during_save=fail_during_save;
    settle();
    CHECK(saves==1); CHECK(links==1);
    fail_write=0; settle();
    CHECK(saves==2); CHECK(links==2);
    reboot(); settle();
    CHECK(saves==2);

    reset("foreign file");
    put_merge(1); put_merge(2);
    put_file(SYNTHESIS "PS000001.TIF",0,1);
    memcpy(files[find_file(SYNTHESIS "PS000002.TIF")].data,"no",2);
    put_merge(3);
    settle();
    CHECK(publications==1); CHECK(order_is(0,"PS000003.TIF")); CHECK(logged("import_skipped")==2);
    CHECK(has("PS000001.TIF")); CHECK(has("PS000002.TIF"));
    const int parsed=parses;
    merge_link_hold(0);
    ++deleted; settle();        /* a linked delete: the card is listed again */
    CHECK(parses==parsed); CHECK(saves==1);
    reboot(); settle();
    CHECK(logged("import_skipped")==2); CHECK(saves==1);

    reset("forgotten when the merge writes the name again");
    put_merge(2);
    memcpy(files[find_file(SYNTHESIS "PS000002.TIF")].data,"no",2);
    settle();
    CHECK(!saves);
    put_merge(2);
    merge_import_forget(SYNTHESIS "PS000002.TIF");
    ++deleted; settle();
    CHECK(publications==1);

    reset("a file the merge could not link");
    put_merge(1);
    ticks(1);
    merge_import_skip(SYNTHESIS "PS000001.TIF");
    settle();
    CHECK(!saves);

    reset("another card");
    put_merge(1);
    memcpy(files[find_file(SYNTHESIS "PS000001.TIF")].data,"no",2);
    settle();
    put_merge(1);
    settle();
    CHECK(!saves);
    ++generation[1];
    CHECK(ticks_to_save()>IMPORT_SETTLE);
    CHECK(publications==1);

    reset("read errors");
    put_merge(1); put_merge(2);
    unreadable=SYNTHESIS "PS000001.TIF";
    CHECK(ticks_to_save()>2*IMPORT_BACKOFF);    /* tried again later, then left */
    CHECK(order_is(0,"PS000002.TIF")); CHECK(logged("import_skipped")==1);

    reset("listing fails");
    put_merge(1);
    list_fails=1;
    settle();
    CHECK(lists==IMPORT_TRIES); CHECK(!logged("import_pending")); CHECK(!strcmp(log_failure,"list"));

    static const struct { unsigned status,stage,saves; const char *name,*failure; } writer[]={
        {PROXY_MEMORY,0,3,"no memory","memory"},
        {PROXY_READ,0,3,"read error in the writer","decode"},
        {PROXY_FORMAT,0,1,"unsupported data","decode"},
        {PROXY_WRITER,DCF_JPEG_RESERVE,3,"no reservation","writer"},
        {PROXY_WRITER,DCF_JPEG_FINALIZE,1,"finalize failed","writer"},
        {PROXY_WRITER,DCF_JPEG_METADATA,1,"metadata failed","writer"}
    };
    for (unsigned i=0;i<sizeof(writer)/sizeof(*writer);++i) {
        reset(writer[i].name);
        put_merge(1);
        publish_status=writer[i].status; publish_stage=writer[i].stage;
        for (unsigned n=0;n<20;++n) settle();
        CHECK(saves==writer[i].saves); CHECK(!links); CHECK(!logged("import_pending"));
        CHECK(logged("import_skipped")==1); CHECK(!strcmp(log_failure,writer[i].failure));
    }
}

static void test_delete(void)
{
    reset("an imported photo deletes its file");
    put_merge(1); put_merge(2);
    settle();
    stock_delete(ID(1,1),0);
    settle();
    CHECK(!has("PS000001.TIF")); CHECK(has("PS000002.TIF")); CHECK(links==1);
    CHECK(publications==2);

    reset("no new photo for a file about to be deleted");
    put_merge(1);
    settle();
    z72_u32 token=link_before(ID(1,1),1,1);
    remove_entry(ID(1,1));
    merge_import_forget(SYNTHESIS "PS000001.TIF");
    memset(cards,0,sizeof(cards));              /* as after a card event: list again */
    for (int i=0;i<1000;++i) merge_import_step();
    CHECK(saves==1);
    link_after(token,0);
    for (int i=0;i<1000;++i) merge_import_step();
    CHECK(saves==1);
    CHECK(flush_index());       /* the removal is saved: only the queue is left */
    for (int i=0;i<1000;++i) merge_import_step();
    CHECK(saves==1);            /* queued for the link worker */
    settle();
    CHECK(!has("PS000001.TIF")); CHECK(saves==1); CHECK(!links);

    reset("a file that was kept gets a photo again");
    put_merge(1);
    settle();
    z72_u32 kept_token=link_before(ID(1,1),1,1);
    remove_entry(ID(1,1));
    link_after(kept_token,0);
    fail_delete=1;
    settle();
    CHECK(has("PS000001.TIF")); CHECK(publications==2); CHECK(links==1);
}

static void test_adopt(void)
{
    reset("each format becomes the photo");
    put_name("PS000001.DNG"); put_name("PS000002.TIF"); put_name("PS000003.JPG"); put_name("PS000004.NEFX");
    adopt_on=1;
    settle();
    CHECK(saves==4); CHECK(adopt_calls==4); CHECK(adopt_held==4); CHECK(!links);
    CHECK(!has("PS000001.DNG")); CHECK(!has("PS000002.TIF"));
    CHECK(!has("PS000003.JPG")); CHECK(!has("PS000004.NEFX"));
    CHECK(logged("import_adopted")==4);
    reboot(); settle();
    CHECK(saves==4); CHECK(adopt_calls==4);

    reset("one that stays with its copy is neither an error nor tried in a loop");
    put_name("PS000001.JPG"); put_name("PS000002.TIF");
    adopt_on=1; adopt_gives=ADOPT_KEEP;
    settle();
    CHECK(adopt_calls==2); CHECK(saves==2); CHECK(links==2); CHECK(has("PS000001.JPG"));
    CHECK(!logged("import_skipped"));

    reset("a DNG that already has its photo");
    put_name("PS000001.DNG");
    settle();
    CHECK(saves==1); CHECK(!adopt_calls); CHECK(links==1);
    adopt_on=1;
    settle();
    CHECK(!adopt_calls);        /* nothing asked for another look */
    merge_import_wake();
    settle();
    CHECK(adopt_calls==1); CHECK(saves==1); CHECK(!links); CHECK(!has("PS000001.DNG"));

    reset("a DNG that cannot become a photo keeps its JPEG, and is not tried again");
    put_name("PS000001.DNG"); put_name("PS000002.DNG");
    adopt_on=1; adopt_gives=ADOPT_SKIP;
    settle();
    CHECK(adopt_calls==2); CHECK(saves==2); CHECK(links==2); CHECK(has("PS000001.DNG"));
    merge_import_wake();
    settle();
    CHECK(adopt_calls==2); CHECK(saves==2);

    reset("a failing card: a few tries, then the next file");
    put_name("PS000001.DNG"); put_name("PS000002.TIF");
    adopt_on=1; adopt_gives=ADOPT_RETRY;
    settle();
    CHECK(adopt_calls==2*IMPORT_TRIES); CHECK(saves==2); CHECK(links==2);

    reset("interrupted work is done later");
    put_name("PS000001.DNG");
    adopt_on=1; adopt_gives=ADOPT_LATER;
    ticks(400);
    CHECK(adopt_calls>1); CHECK(saves==1);
    adopt_gives=ADOPT_DONE;
    settle();
    CHECK(!has("PS000001.DNG")); CHECK(saves==1); CHECK(!links);

    reset("never while the camera is in use");
    put_name("PS000001.DNG");
    settle();
    adopt_on=1; busy_reason=2;
    merge_import_wake();
    settle();
    CHECK(!adopt_calls);
}

/* ---- all at once, from the menu ---- */

static unsigned reports,last_number,last_total,last_percent,backwards;
static int asked_cancel;
static void ask_report(unsigned number,unsigned total,unsigned percent)
{
    if (!number || number>total || percent>100 || number<last_number ||
        (number==last_number && percent<last_percent)) ++backwards;
    ++reports; last_number=number; last_total=total; last_percent=percent;
}
static int ask_stop(void) { return asked_cancel; }
static void ask_cancel(void) { if (saves==2) asked_cancel=1; }
static struct merge_import_total ask(void)
{
    reports=last_number=last_total=last_percent=0;
    return merge_import_all(ask_stop,ask_report,0);
}
static void sleep_ages(void) { ++cards[0].age; ++cards[1].age; if (asked_cancel==2) asked_cancel=1; }
static int ask_stop_late(void) { return asked_cancel==1; }
#define TOTAL(t,a,b,c) CHECK((t).shown==(a) && (t).failed==(b) && (t).total==(c))

static void test_asked(void)
{
    asked_cancel=0;
    reset("all at once, although the camera is not idle");
    put_name("PS000001.DNG"); put_name("PS000002.TIF"); put_name("PS000003.JPG"); put_name("PS000004.NEFX");
    adopt_on=1; busy_reason=3; encoder_wanted=1;
    ticks(200);
    CHECK(!saves);
    struct merge_import_total t=ask();
    TOTAL(t,4,0,4); CHECK(saves==4); CHECK(adopt_calls==4); CHECK(!links); CHECK(reports>=8); CHECK(!backwards);
    CHECK(last_number==4); CHECK(last_total==4);
    CHECK(!has("PS000001.DNG")); CHECK(!has("PS000004.NEFX"));
    t=ask();
    TOTAL(t,0,0,0); CHECK(!reports); CHECK(saves==4);
    encoder_wanted=0; busy_reason=0;
    settle();
    CHECK(saves==4); CHECK(!asked_stop); CHECK(!asked_report);      /* the background goes on as before */

    reset("more files than one listing holds");
    for (unsigned i=1;i<=40;++i) put_merge(i);
    adopt_on=1; busy_reason=3; ticks(1);
    t=ask();
    TOTAL(t,40,0,40); CHECK(saves==40); CHECK(!backwards);

    reset("cancelled: what is done stays, the rest comes the next time");
    for (unsigned i=1;i<=5;++i) put_merge(i);
    adopt_on=1; busy_reason=3; ticks(1); during_save=ask_cancel;
    t=ask();
    TOTAL(t,1,0,5); CHECK(saves==2); CHECK(adopt_calls==1); CHECK(t.stopped);
    t=ask();
    TOTAL(t,0,0,0); CHECK(t.stopped);           /* not the same as nothing left to do */
    asked_cancel=0; during_save=0;
    t=ask();
    TOTAL(t,4,0,4); CHECK(adopt_calls==5); CHECK(!links); CHECK(!t.stopped);

    reset("a file that the background gave up is tried again");
    put_name("PS000001.DNG");
    adopt_on=1; publish_status=PROXY_FORMAT;
    settle();
    CHECK(saves==1); CHECK(logged("import_skipped")==1);
    publish_status=0; busy_reason=3;
    t=ask();
    TOTAL(t,1,0,1); CHECK(saves==2);

    reset("a file that cannot be shown does not stop the others");
    put_name("PS000001.DNG"); put_name("PS000002.TIF"); put_name("PS000003.NEFX");
    unreadable=SYNTHESIS "PS000002.TIF";
    adopt_on=1; busy_reason=3; ticks(1);
    t=ask();
    TOTAL(t,2,1,3); CHECK(has("PS000002.TIF"));

    reset("a protected copy already shows its merge");
    put_name("PS000001.DNG");
    adopt_on=1; adopt_gives=ADOPT_SKIP; busy_reason=3; ticks(1);
    t=ask();
    TOTAL(t,1,0,1); CHECK(links==1);

    reset("the index cannot be written: no photo without a link");
    put_name("PS000001.DNG"); put_name("PS000002.DNG");
    adopt_on=1; busy_reason=3; ticks(1); fail_write=1;
    t=ask();
    CHECK(!t.shown); CHECK(t.failed==1); CHECK(!saves);

    reset("a failing directory is an error, not an empty one");
    put_name("PS000001.DNG");
    adopt_on=1; busy_reason=3; ticks(1); list_fails=1;
    t=ask();
    CHECK(!t.shown); CHECK(t.failed);
    list_fails=0;

    reset("not while a computer uses the card");
    put_name("PS000001.DNG");
    ticks(1); usb=IMPORT_USB_HOST;
    t=ask();
    CHECK(t.failed); CHECK(!saves);
    usb=0;

    reset("a photo that may exist without a link is not made twice");
    put_name("PS000001.DNG"); put_name("PS000002.DNG");
    adopt_on=1; busy_reason=3; ticks(1);
    merge_import_skip(SYNTHESIS "PS000001.DNG");
    publish_status=PROXY_WRITER; publish_stage=DCF_JPEG_FINALIZE;
    t=ask();
    TOTAL(t,0,1,1); CHECK(saves==1);
    publish_status=publish_stage=0;
    t=ask();
    TOTAL(t,0,0,0); CHECK(saves==1);
    busy_reason=0; merge_import_wake(); settle();
    CHECK(saves==1);

    reset("a photo missing just after power-up: only once the catalogue is complete");
    put_name("PS000001.TIF");
    settle();
    CHECK(links==1);
    remove_entry(table[0].proxy);
    reboot(); busy_reason=3; ticks(1);
    on_sleep=sleep_ages; asked_cancel=2;
    t=merge_import_all(ask_stop_late,ask_report,0);
    TOTAL(t,0,0,0); CHECK(t.stopped); CHECK(saves==1); CHECK(cards[1].age<IMPORT_CONFIRM);
    asked_cancel=0;
    t=ask();
    TOTAL(t,1,0,1); CHECK(saves==2); CHECK(cards[1].age>=IMPORT_CONFIRM);
    on_sleep=0;

    reset("ready only when the link worker has seen the cards");
    watch_ready=0;
    ticks(3); CHECK(!merge_import_ready());
    watch_ready=1; CHECK(!merge_import_ready());
    ticks(1); CHECK(merge_import_ready());
    ready_letter[1]=0; CHECK(!merge_import_ready());
    ticks(1); CHECK(merge_import_ready());
    reset("no card known yet is not the same as no card");
    ready_letter[0]=ready_letter[1]=0;
    CHECK(!merge_import_ready());
    ticks(1); CHECK(merge_import_ready());

    reset("a save in the background keeps the camera awake");
    put_name("PS000001.DNG");
    awake=0; ticks(IMPORT_SETTLE/2); CHECK(!awake);
    settle(); CHECK(saves==1); CHECK(awake);
    const unsigned before=awake;
    settle(); CHECK(awake==before);
}

int main(void)
{
    test_import();
    test_idle();
    test_duplicates();
    test_failures();
    test_delete();
    test_adopt();
    test_asked();
    printf("test_merge_import: %s (%d failures)\n",failures ? "FAIL" : "OK",failures);
    return failures!=0;
}
