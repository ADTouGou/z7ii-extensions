/* SPDX-License-Identifier: MIT */
#include "features.h"
#include "portrait.h"
#include "extension_settings.h"

static u32 enabled=1;
static int valid(u32 value) { return value<=1; }
static struct extension_settings_file config=Z72_EXTENSION_SETTINGS("ROTDEV",0x31544f52u,valid);

u32 rotation_enabled(void) { return __atomic_load_n(&enabled,__ATOMIC_ACQUIRE)!=0; }

static void restore(void)
{
    int value=extension_settings_select(&config);
    __atomic_store_n(&enabled,value!=0,__ATOMIC_RELEASE);
}

int rotation_set_enabled(u32 value)
{
    if (value==rotation_enabled()) return 1;
    if (!extension_settings_save(&config,value)) return 0;
    __atomic_store_n(&enabled,value,__ATOMIC_RELEASE);
    return 1;
}

__attribute__((visibility("hidden"))) const struct z72_feature z72_portrait_display={
    .prepare_hooks=portrait_input_ready,.install_hooks=portrait_input_install,.load_settings=restore,
    .update_live=portrait_live_before,.after_live=portrait_live_after,.layout_draw=portrait_draw,
    .photo_i=&portrait_photo_i,.update_i_layout=portrait_menu_update,.observe_display_frame=portrait_menu_frame
};
