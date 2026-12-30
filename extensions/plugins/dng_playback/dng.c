/* SPDX-License-Identifier: MIT */
/* Lets the stock catalogue and playback accept DNG files in DCIM. A DNG is catalogued as a
 * NEF, whose decoder shows the JPEG previews any TIFF-based raw file can carry. A spare bit
 * of the catalogue object remembers the real extension, so that every path the camera
 * builds from the object (open, delete, protect) names the DNG. */
#include "dng_playback.h"
#include "features.h"
#include "inline_call.h"

typedef z72_u32 u32;
enum { TYPE_NEF=1, EXTENSION_DNG=0x00474e44, NATIVE_PARSE=0x104b580d, NATIVE_NAME=0x104b5ccd,
       NATIVE_ADD_TYPE=0x104b5a1d };
static const char dng_extension[4] __attribute__((aligned(4)))="DNG";

/* File name to type: the argument points to the upper-case extension. */
__attribute__((used)) static u32 parse_extension(const u32 *extension)
{
    if (*extension==EXTENSION_DNG) return TYPE_NEF;
    return ((u32 (*)(const u32 *))NATIVE_PARSE)(extension);
}

/* The native callee leaves r12 alone and its caller keeps the file number there. */
__attribute__((naked)) static void parse_extension_entry(void)
{
    __asm__ volatile("push {r2,r3,r12,lr}\n bl parse_extension\n pop {r2,r3,r12,pc}");
}

/* The call that adds the parsed type to the new object. r4 still points to the four digits
 * of the name, followed by the dot and the extension. */
__attribute__((used)) static void add_type(unsigned char *object,u32 type,const unsigned char *digits)
{
    ((void (*)(unsigned char *,u32))NATIVE_ADD_TYPE)(object,type);
    const unsigned char *e=digits+5;
    if (type==TYPE_NEF && e[0]=='D' && e[1]=='N' && e[2]=='G' && !e[3])
        *(unsigned short *)(object+DNG_TYPES)|=DNG_FLAG;
}
__attribute__((naked)) static void add_type_entry(void)
{
    __asm__ volatile("mov r2,r4\n b.w add_type");
}

/* Type to extension while a name is built. r4 points to the name prefix in the object and
 * r3 keeps the file number for the caller. */
__attribute__((used)) static const char *extension_name(u32 type,const unsigned char *prefix)
{
    if (type==TYPE_NEF && (*(const unsigned short *)(prefix+DNG_TYPES-DNG_PREFIX)&DNG_FLAG)) return dng_extension;
    return ((const char *(*)(u32))NATIVE_NAME)(type);
}
__attribute__((naked)) static void extension_name_entry(void)
{
    __asm__ volatile("push {r2,r3,r12,lr}\n mov r1,r4\n bl extension_name\n pop {r2,r3,r12,pc}");
}

/* The same for a path built from the file number alone. r9 holds the number. */
__attribute__((used)) static const char *extension_of_id(u32 type,u32 id)
{
    if (type==TYPE_NEF) {
        u32 object[16]={0},physical=0;
        if (((u32 (*)(u32,void *,u32 *))0x105072ef)(id,object,&physical)==0x043a0080 && physical &&
            (((const unsigned char *)object)[DNG_TYPES+1]&(DNG_FLAG>>8))) return dng_extension;
    }
    return ((const char *(*)(u32))NATIVE_NAME)(type);
}
__attribute__((naked)) static void extension_of_id_entry(void)
{
    __asm__ volatile("mov r1,r9\n b.w extension_of_id");
}

/* The types a delete goes through, one bit after another until none is left. It cannot take
 * the spare bit away and would never end. r0 points to its copy of the object. */
__attribute__((naked)) static void delete_types_entry(void)
{
    __asm__ volatile("ldrh r0,[r0,%0]\n bic r0,r0,%1\n bx lr"::"i"(DNG_TYPES),"i"(DNG_FLAG));
}

static const struct { struct z72_inline_site site; void (*target)(void); } hooks[]={
    {{.site=0x104b5a82u,.original=0xfec3f7ffu,.continuation=0x4603280cu,.island=0x100ff868u},parse_extension_entry},
    {{.site=0x104b5ac0u,.original=0xffacf7ffu,.continuation=0xe7844628u,.island=0x100ff870u},add_type_entry},
    {{.site=0x104b5d46u,.original=0xffc1f7ffu,.continuation=0x4622a122u,.island=0x100ff878u},extension_name_entry},
    {{.site=0x10508a76u,.original=0xf929f7adu,.continuation=0xd00f0006u,.island=0x100ff880u},extension_of_id_entry},
    {{.site=0x10567918u,.original=0xf9a9f74eu,.continuation=0x46384683u,.island=0x100ff888u},delete_types_entry},
};
static u32 installed;

/* The catalogue of a card keeps the listing of each folder it has read and reads a missing one
 * on demand. Dropping a listing makes the camera read that folder again, now with the DNGs. */
enum { CATALOG_FOLDERS=0x186ac0, CATALOG_CURRENT=0x1c0b60, CATALOG_MUTEX=0x1dd410, CATALOG_OK=0x043a0080,
       INSTALL_TRIES=50 };
#define NATIVE(a,r,...) ((r (*)(__VA_ARGS__))(a))
void dng_playback_refresh(u32 card,u32 number)
{
    const u32 catalog=NATIVE(0x10509395u,u32,u32)(card);
    if (!catalog || !dng_playback_ready() || NATIVE(0x104b791bu,u32,u32,u32,u32)(catalog+CATALOG_MUTEX,100,100)!=CATALOG_OK)
        return;
    const u32 folders=catalog+CATALOG_FOLDERS;
    for (u32 folder=NATIVE(0x104b576fu,u32,u32)(folders);folder;folder=NATIVE(0x104b5781u,u32,u32,u32)(folders,folder)) {
        if ((number && NATIVE(0x104b50b5u,u32,u32)(folder)!=number) || !NATIVE(0x104b513bu,u32,u32)(folder)) continue;
        NATIVE(0x104b5085u,void,u32,u32)(folder,0);
        NATIVE(0x10492c5du,void,u32,u32)(catalog,folder);
        /* Playback asks the kept counts of the current folder, not the listing. */
        const u32 name=NATIVE(0x104b50b5u,u32,u32)(folder);
        if (NATIVE(0x104b5f29u,u32,u32)(catalog+CATALOG_CURRENT)==name &&
            NATIVE(0x104932e1u,u32,u32,u32)(catalog,name)==folder)
            NATIVE(0x104938fdu,void,u32,u32)(catalog,folder);
    }
    NATIVE(0x104b7963u,u32,u32)(catalog+CATALOG_MUTEX);
}

static void install(void)
{
    /* Names last to first: a DNG must never be catalogued without its flag and its name. */
    for (u32 i=sizeof(hooks)/sizeof(*hooks);i--;) {
        enum z72_inline_result result=Z72_INLINE_BUSY;
        for (u32 attempt=0;attempt<INSTALL_TRIES && result==Z72_INLINE_BUSY;++attempt) {
            if (attempt) NATIVE(0x103dc539u,void,u32)(10);
            result=z72_inline_call_install(&hooks[i].site,(u32)hooks[i].target);
        }
        if (result!=Z72_INLINE_READY) return;
        ++installed;
    }
    for (u32 card=0;card<2;++card) dng_playback_refresh(card,0);
}
int dng_playback_ready(void) { return installed==sizeof(hooks)/sizeof(*hooks); }

const struct z72_feature z72_dng_playback={.install_hooks=install};
