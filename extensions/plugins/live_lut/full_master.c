/* SPDX-License-Identifier: MIT */
#include "full_master.h"
#include "full_copy.h"
#include "card_read.h"
#include "../flexible_color/flexible.h"
#include "isp_peer.h"
#include "extension_settings.h"
#include "host_version.h"
#include "full_pixels.h"
#include "slave_peer.h"
#include "subject_af.h"

static struct lut_peer *remote;
static void *owner,*pending;
static u32 *table,*candidate;
static u32 enabled,worker_mask,loaded,requested,changing,selected;

static struct z72_subject_af_task workers[2];
static _Alignas(64) unsigned char tiles[2][2*FULL_ROWS*FULL_WIDTH];

static void assist(unsigned index)
{
    struct lut_lane *lane=&remote->lanes[index];
    unsigned char *tile=tiles[index];
    u32 serial=0;
    for(;;) {
        z72_slave_peer_invalidate(&lane->job,sizeof(lane->job));
        u32 next=*(volatile u32 *)&lane->job.serial;
        u32 width=lane->job.width;
        if(next==serial || !width || width>FULL_WIDTH || (width&3u)) {
            Z72_CARD_CALL(0x103dc539u,void,u32)(__atomic_load_n(&enabled,__ATOMIC_ACQUIRE) ? 3 : 50);
            continue;
        }
        u32 bytes=2*FULL_ROWS*width;
        full_tile_sync(lane->tile,bytes,0);
        full_copy_aligned(tile,lane->tile,bytes);
        full_strip(tile,width,FULL_ROWS,table);
        full_copy_aligned(lane->tile,tile,bytes);
        full_tile_sync(lane->tile,bytes,1);
        serial=next;
        lane->completed=serial;
        z72_slave_peer_clean(&lane->completed,4);
    }
}

static void assist0(void *unused) { (void)unused; assist(0); }
static void assist1(void *unused) { (void)unused; assist(1); }

static int connect_jpeg(void)
{
    if(remote) return 1;
    if(z72_host_detect()!=Z72_HOST_R5) return 0;
    const volatile struct z72_isp_peer_directory *directory=(const void *)z72_slave_peer_image();
    if(!directory) return 0;
    z72_slave_peer_invalidate(directory,sizeof(*directory));
    if(directory->marker!=ISP_PEER_DIRECTORY_MAGIC) return 0;
    const volatile struct z72_slave_peer_header *header=&directory->jpeg;
    if(header->protocol!=LUT_PEER_PROTOCOL || header->version!=LUT_PEER_VERSION ||
       header->bytes!=sizeof(struct lut_peer)) return 0;
    struct lut_peer *peer=z72_slave_peer_alias((u32)header->mailbox,sizeof(*peer));
    u32 offset=(u32)peer-(u32)directory;
    if(!peer || offset<64 || offset>Z72_SLAVE_MAX_IMAGE-sizeof(*peer)) return 0;
    z72_slave_peer_invalidate(&peer->ready,4);
    if(!peer->ready) return 0;
    remote=peer;
    return 1;
}

static int read_table(const char *filename,unsigned char *data,u32 preview_hash)
{
    char path[7+CLOUD_FILENAME]="?:\\LUT\\";
    path[0]=extension_settings_module_drive();
    u32 n=7;
    while(*filename && n<sizeof(path)-1) path[n++]=*filename++;
    if(*filename || n<12 || !path[0]) return 0;
    path[n-3]='Y';
    path[n-2]='3';
    path[n-1]='D';
    u32 file[10];
    if(!card_open(file,path)) return 0;
    _Alignas(64) u32 info[16];
    int ok=!file[7] && file[6]==16+FULL_BYTES && card_read(file,info,sizeof(info),16,0)
        && info[0]==0x32443359u && info[2]==FULL_EDGE && info[3]==FULL_BYTES;
    if(!data) return card_close(file) && ok;
    for(u32 pos=0;ok && pos<FULL_BYTES;) {
        u32 left=FULL_BYTES-pos;
        u32 bytes=left<65536 ? left : 65536;
        ok=card_read(file,data+pos,(bytes+64u)&~63u,bytes,bytes==left);
        pos+=bytes;
    }
    if(!card_close(file) || !ok) return 0;
    for(u32 i=0;i<FULL_BYTES;++i) preview_hash=(preview_hash^data[i])*16777619u;
    return preview_hash==info[1];
}

int full_available(const char *filename)
{
    return connect_jpeg() && read_table(filename,0,0);
}

/* The color publisher serializes control changes. Do not hold its mutex
 * across file I/O or rebuilding the fast columns. */
void full_enable(u32 slot)
{
    selected=slot;
    u32 active=slot && slot==loaded && !changing;
    if(!remote || active==enabled) return;
    remote->control.enabled=active;
    z72_slave_peer_clean(&remote->control,sizeof(remote->control));
    __atomic_store_n(&enabled,active,__ATOMIC_RELEASE);
}

int full_grading(void)
{
    if(!__atomic_load_n(&enabled,__ATOMIC_ACQUIRE)) return 0;
    z72_slave_peer_invalidate(&remote->busy,4);
    return remote->busy==LUT_GRADING;
}

static int consumers_idle(void)
{
    z72_slave_peer_invalidate(&remote->busy,4);
    if(remote->busy) return 0;
    z72_slave_peer_invalidate(remote->helper,sizeof(remote->helper));
    for(u32 i=0;i<2;++i) {
        struct lut_lane *lane=&remote->lanes[i];
        z72_slave_peer_invalidate(&lane->job,sizeof(lane->job));
        if(remote->helper[i].value || lane->job.serial!=*(volatile u32 *)&lane->completed) return 0;
    }
    return 1;
}

int full_prepare(const char *filename,u32 hash,u32 slot)
{
    u32 empty=0;
    if(!remote || !__atomic_compare_exchange_n(&requested,&empty,slot,0,
                                               __ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return 0;
    if(loaded==slot) return 1;
    pending=Z72_CARD_CALL(0x1034fe31u,void *,u32,u32)(FULL_BYTES+127u,1u);
    candidate=(void *)(((u32)pending+63u)&~63u);
    if(pending && read_table(filename,(void *)candidate,hash)) {
        FN(0x103d5919u,void,u32 *)(cloud_style_mutex);
        changing=1;
        full_enable(selected);
        int idle=consumers_idle();
        FN(0x103d58fbu,void,u32 *)(cloud_style_mutex);
        if(idle) return 1;
    }
    full_finish(0);
    return 0;
}

void full_finish(int saved)
{
    if(saved && pending) {
        void *previous=owner;
        owner=pending;
        pending=previous;
        table=candidate;
        full_expand(table);
        Z72_CARD_CALL(0x10360facu,void,void *,const void *,u32)(remote->table,table,FULL_BYTES);
        z72_slave_peer_clean(remote->table,FULL_BYTES);
        if(!loaded) {
            if(z72_subject_af_start_task(&workers[1],2,assist1)) worker_mask|=2;
            if(z72_subject_af_start_task(&workers[0],1,assist0)) worker_mask|=1;
        }
        remote->control.workers=worker_mask;
        ++remote->control.generation;
        z72_slave_peer_clean(&remote->control,sizeof(remote->control));
    }
    if(pending) Z72_CARD_CALL(0x1034fe7fu,void,void *)(pending);
    pending=0;
    FN(0x103d5919u,void,u32 *)(cloud_style_mutex);
    if(saved) loaded=requested;
    changing=0;
    full_enable(selected);
    FN(0x103d58fbu,void,u32 *)(cloud_style_mutex);
    __atomic_store_n(&requested,0,__ATOMIC_RELEASE);
}
