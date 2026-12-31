/* SPDX-License-Identifier: MIT */
#include "hplus.h"
#include "extension_settings.h"
#include "photo_menu.h"
#include "setup_switch.h"

typedef z72_u32 u32;
enum { ENABLE_ID=0x3850u };
static u32 enabled;
static int valid(u32 value) { return value<=1; }
static struct extension_settings_file config=Z72_EXTENSION_SETTINGS("HPLUSM",0x314d5048u,valid);
static const struct z72_feature_setup menu;
static struct setup_switch_menu choice;
static z72_open_setup_choice open_choice;

int mechanical_hplus_enabled(void) { return __atomic_load_n(&enabled,__ATOMIC_ACQUIRE)!=0; }
static u32 status(void) { return mechanical_hplus_enabled() ? 0xd2u : 0xd1u; }

static void load(void)
{
    __atomic_store_n(&enabled,extension_settings_select(&config)==1,__ATOMIC_RELEASE);
}

static void install(void)
{
    if (mechanical_hplus_enabled() && !mechanical_hplus_install()) {
        __atomic_store_n(&enabled,0,__ATOMIC_RELEASE);
        z72_photo_menu_refresh_status(&menu);
    }
}

static u32 save(u32 value)
{
    if (value==(u32)mechanical_hplus_enabled()) return 0;
    if (value && !mechanical_hplus_install()) return 1;
    if (!extension_settings_save(&config,value)) return 1;
    __atomic_store_n(&enabled,value,__ATOMIC_RELEASE);
    z72_photo_menu_refresh_status(&menu);
    return 0;
}

static void init(const u32 *page)
{
    setup_switch_page_init(page,choice.title[0],ENABLE_ID+!mechanical_hplus_enabled());
}
static u32 open(u32 a,u32 b,u32 c,u32 d)
{
    (void)a; (void)b; (void)c; (void)d;
    return open_choice(choice.header,choice.callbacks);
}
static u32 on(u32 a,u32 b,u32 c,u32 d) { (void)a;(void)b;(void)c;(void)d;return save(1); }
static u32 off(u32 a,u32 b,u32 c,u32 d) { (void)a;(void)b;(void)c;(void)d;return save(0); }
static const struct setup_switch_menu *prepare(u32 text,u32 *cell,u32 row,z72_open_setup_choice opener)
{
    (void)cell; (void)row;
    const z72_menu_callback actions[]={on,off};
    setup_switch_prepare(&choice,ENABLE_ID,actions,init);
    choice.title[0]=text;
    choice.title[1]=1;
    open_choice=opener;
    return &choice;
}

static const unsigned short *help(u32 language,u32 offset)
{
    (void)offset;
    if (language==1) return u"机械快门约 14 张/秒，电子前帘约\n13 张/秒。需使用 1/320 秒或更快、\nFX、仅 RAW（大、12 位）以及\n单点 AF 或手动对焦。";
    if (language==2) return u"機械快門約 14 張/秒，電子前簾約\n13 張/秒。需使用 1/320 秒或更快、\nFX、僅 RAW（大、12 位元）以及\n單點 AF 或手動對焦。";
    return u"About 14 fps mechanical, 13 fps\nelectronic front-curtain. Needs\n1/320 s or faster, FX, RAW only\n(L, 12-bit), Single-point or MF.";
}

static const struct z72_feature_setup menu={
    .group=Z72_PHOTO_GROUP,
    .labels={u"Mechanical shutter H+ boost",u"机械快门 H+ 提速",u"機械快門 H+ 提速"},
    .open=open,.value=status,.prepare=prepare,.label_count=2,.label=help,.help=1
};

__attribute__((visibility("hidden"))) const struct z72_feature z72_mechanical_hplus={
    .setup=&menu,.load_settings=load,.install_hooks=install
};
