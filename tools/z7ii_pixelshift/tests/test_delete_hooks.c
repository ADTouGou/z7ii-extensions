/* SPDX-License-Identifier: MIT */
/*
 * test_delete_hooks: the owner of the stock delete call sites
 * (extensions/sdk/playback/delete_hooks.c, compiled from there): which sites are patched
 * and cascade, the observer order, the burst override and the card watch.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void *fake_call(unsigned address);
#define DELETE_HOOKS_CALL(a,r,...) ((r (*)(__VA_ARGS__))fake_call(a))

#include "../../../extensions/sdk/playback/delete_hooks.c"

static int failures;
#define CHECK(x) do { if (!(x)) { ++failures; printf("FAIL line %d: %s\n",__LINE__,#x); } } while (0)

static char order[64];
static void note(char c) { size_t n=strlen(order); if (n+1<sizeof(order)) order[n]=c,order[n+1]=0; }
static u32 seen_cascade,seen_token[2],seen_result[2],stock_result;
static u32 before_a(u32 id,u32 mode,u32 cascade) { (void)id; (void)mode; seen_cascade=cascade; note('a'); return 11; }
static void after_a(u32 token,u32 result) { seen_token[0]=token; seen_result[0]=result; note('A'); }
static u32 before_b(u32 id,u32 mode,u32 cascade) { (void)id; (void)mode; (void)cascade; note('b'); return 22; }
static void after_b(u32 token,u32 result) { seen_token[1]=token; seen_result[1]=result; note('B'); }
static const struct z72_delete_observer observer_a={before_a,after_a},observer_b={before_b,after_b};
static struct z72_feature slots[Z72_FEATURE_COUNT];
const struct z72_feature *const z72_feature_registry[Z72_FEATURE_COUNT]={&slots[0],&slots[1],&slots[2]};

static u32 stock(u32 id,u32 mode) { (void)id; (void)mode; note('s'); return stock_result; }
u32 z72_playback_translate(u32 address) { return address; }

enum { SITES=64 };
static u32 sites[SITES],targets[SITES],patched,patch_fails;
int z72_playback_patch_calls(const z72_u32 *list,z72_u32 count,z72_u32 target)
{
    if (patch_fails) return 0;
    for (u32 i=0;i<count && patched<SITES;++i,++patched) { sites[patched]=list[i]; targets[patched]=target; }
    return 1;
}
static enum z72_inline_result inline_results[8];
static u32 installs,inline_sites[8],media_target;
enum z72_inline_result z72_inline_call_install(const struct z72_inline_site *site,z72_u32 target)
{
    inline_sites[installs&7]=site->site; media_target=target;
    return inline_results[installs++&7];
}
static u32 catalogues[2]={0x500,0x600},forwarded;
static u32 mounted(u32 card) { return catalogues[card]; }
static void native_replace(u32 instance,u32 handle) { (void)instance; (void)handle; ++forwarded; }
static void *fake_call(unsigned address)
{
    switch (address) {
    case 0x1063f28bu: return (void *)stock;
    case 0x106d3649u: return (void *)mounted;
    case 0x1048e9ebu: return (void *)native_replace;
    default: fprintf(stderr,"unexpected firmware call %08x\n",address); exit(2);
    }
}

static u32 override_calls,override_cascade;
static u32 override_delete(u32 id,u32 mode,u32 cascade)
{
    ++override_calls; override_cascade=cascade;
    return z72_stock_delete(id,mode,cascade);
}

static void test_sites(void)
{
    /* Every stock caller of 1063f28a, and whether it cascades. */
    static const struct { u32 site; int cascade; } expected[]={
        {0x1066eda6u,1},{0x1066ee18u,1},{0x1066ee26u,1},{0x1066ee46u,1},{0x1066ee6eu,1},{0x1066ee86u,1},
        {0x1067080au,1},{0x106709b8u,1},{0x10670730u,1},
        {0x1065fdd6u,0},{0x106700e6u,0},{0x10670b0cu,0}
    };
    CHECK(z72_delete_hooks_prepare()); CHECK(!patched);     /* nothing to observe */
    slots[1].deletes=&observer_a;
    CHECK(z72_delete_hooks_prepare());
    CHECK(patched==12);
    for (u32 i=0;i<12;++i) {
        u32 found=0,cascade=0;
        for (u32 j=0;j<patched;++j)
            if (sites[j]==expected[i].site) { ++found; cascade=targets[j]==ADDRESS(delete_cascading); }
        CHECK(found==1);
        CHECK((int)cascade==expected[i].cascade);
    }
    for (u32 j=0;j<patched;++j) CHECK(targets[j]==ADDRESS(delete_cascading) || targets[j]==ADDRESS(delete_plain));
    patched=0; patch_fails=1; CHECK(!z72_delete_hooks_prepare()); patch_fails=0;
    slots[1].deletes=0;
    z72_delete_set_override(override_delete);
    patched=0; CHECK(z72_delete_hooks_prepare()); CHECK(patched==12);
    z72_delete_set_override(0);
}

static void test_dispatch(void)
{
    slots[0].deletes=&observer_a; slots[2].deletes=&observer_b;
    order[0]=0; stock_result=0x20;
    CHECK(delete_cascading(5,1)==0x20);
    CHECK(!strcmp(order,"absBA"));
    CHECK(seen_cascade==1); CHECK(seen_token[0]==11 && seen_token[1]==22);
    CHECK(seen_result[0]==0x20 && seen_result[1]==0x20);
    stock_result=0; CHECK(delete_plain(5,1)==0); CHECK(seen_cascade==0); CHECK(seen_result[0]==0);
    z72_delete_set_override(override_delete);
    order[0]=0; delete_cascading(5,0); CHECK(override_calls==1 && override_cascade==1); CHECK(!strcmp(order,"absBA"));
    delete_plain(5,0); CHECK(override_calls==2 && override_cascade==0 && seen_cascade==0);
    z72_delete_set_override(0);
}

static void test_watch(void)
{
    CHECK(!z72_card_watch_ready());
    inline_results[0]=Z72_INLINE_BUSY; inline_results[1]=Z72_INLINE_READY;
    inline_results[2]=Z72_INLINE_BUSY; inline_results[3]=Z72_INLINE_READY;
    CHECK(z72_card_watch_install()==Z72_INLINE_BUSY);
    CHECK(z72_card_watch_install()==Z72_INLINE_BUSY); CHECK(!z72_card_watch_ready());
    CHECK(z72_card_watch_install()==Z72_INLINE_READY); CHECK(z72_card_watch_ready());
    CHECK(z72_card_watch_install()==Z72_INLINE_READY);
    CHECK(installs==4); CHECK(inline_sites[0]==0x106d2c52u && inline_sites[3]==0x106d2d6eu);
    CHECK(media_target==ADDRESS(replace_card_catalog));
    CHECK(z72_card_handle(1)==0x600);
    replace_card_catalog(0x600,1); CHECK(z72_card_generation(1)==1 && z72_card_generation(0)==0);
    replace_card_catalog(0x500,1); CHECK(z72_card_generation(0)==1);
    replace_card_catalog(0x700,1); CHECK(z72_card_generation(0)==1 && z72_card_generation(1)==1);
    CHECK(forwarded==3);
    /* A mismatch is final. */
    watch_state=Z72_INLINE_BUSY; watched=0; installs=0; inline_results[0]=Z72_INLINE_MISMATCH;
    CHECK(z72_card_watch_install()==Z72_INLINE_MISMATCH);
    CHECK(z72_card_watch_install()==Z72_INLINE_MISMATCH);
    CHECK(installs==1); CHECK(!z72_card_watch_ready());
}

int main(void)
{
    test_sites();
    test_dispatch();
    test_watch();
    printf("test_delete_hooks: %s (%d failures)\n",failures ? "FAIL" : "OK",failures);
    return failures!=0;
}
