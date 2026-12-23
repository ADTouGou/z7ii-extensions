/* SPDX-License-Identifier: MIT */
#include "bird_af.h"
#include "features.h"
#include "extension_settings.h"
#include "../custom_wide_af/subject.h"
#include "icons.h"
#include "menu_font.h"
#include "glyphs.h"

typedef z72_u32 u32;
static int valid(u32 area) { return !area || area==BIRD_AF_WIDE || area==BIRD_AF_AUTO; }
static struct extension_settings_file cfg=Z72_EXTENSION_SETTINGS("BIRDDEV",0x31445242u,valid);
static struct wide_subject_provider subject={
    .prepare=bird_af_prepare,.detector=&bird_detector
};

/* Import older combined-area selections only when AFDETECT is absent. */
static void legacy(const u32 *words,u32 count)
{
    (void)count;
    subject.legacy_area=words[0];
}

static const u32 defaults[]={0};
static const struct extension_settings_profile profiles[]={
    {.file=&cfg,.defaults=defaults,.count=1,.apply=legacy,.user_slot_selection_mask=~0u},
    {0},
};
static int register_subject(void) { return wide_register_subject(WIDE_SUBJECT_BIRDS,&subject); }
static const unsigned short *label(u32 language,u32 offset)
{
    (void)offset;
    static const unsigned short *const labels[]={u"Birds",u"鸟类",u"鳥類"};
    return labels[language];
}
static void bind(u32 first,u32 icon)
{
    subject.label=first;
    subject.icon=icon;
}
#define IMAGE(data) {0x100,sizeof(data),{0,0},data}
static const struct z72_icon_resource images[]={
    IMAGE(bird_wide_foreground),IMAGE(bird_wide_outline),IMAGE(bird_auto_foreground),IMAGE(bird_auto_outline)
};
static const unsigned short font_labels[]={0};
static const struct z72_menu_font font={glyphs,sizeof(glyphs)/sizeof(*glyphs),font_labels,1};
static const struct z72_menu_resources resources={
    .labels=1,.label=label,.icons=4,.images=images,.bind=bind,.menu_font=&font
};
__attribute__((visibility("hidden"))) const struct z72_feature z72_bird_af={
    .resources=&resources,.subject_af=&bird_detector,.prepare_hooks=register_subject,
#if defined(Z72_BIRD_S4)
    .diagnostics=&bird_timing_diagnostics,
#endif
    .settings_profiles=profiles
};
