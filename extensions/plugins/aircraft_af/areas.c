/* SPDX-License-Identifier: MIT */
#include "aircraft_af.h"
#include "features.h"
#include "extension_settings.h"
#include "../custom_wide_af/subject.h"
#include "menu_font.h"
#include "glyphs.h"
#include "icons.h"

typedef z72_u32 u32;
enum { AIRCRAFT_AUTO=1, AIRCRAFT_WIDE=2 }; /* Keep 1 for earlier AIRDEV.CFG files. */
static int valid(u32 value) { return value<=AIRCRAFT_WIDE; }
static struct extension_settings_file file=Z72_EXTENSION_SETTINGS("AIRDEV",0x31524941u,valid);

static struct wide_subject_provider subject={
    .prepare=z72_subject_af_prepare,.detector=&aircraft_detector
};

/* Import older combined-area selections only when AFDETECT is absent. */
static void legacy(const u32 *words,u32 count)
{
    (void)count;
    subject.legacy_area=words[0]==AIRCRAFT_WIDE ? 4 : words[0]==AIRCRAFT_AUTO ? 6 : 0;
}

static const u32 defaults[]={0};
static const struct extension_settings_profile profiles[]={
    {.file=&file,.defaults=defaults,.count=1,.apply=legacy,.user_slot_selection_mask=~0u},
    {0},
};
static int register_subject(void) { return wide_register_subject(WIDE_SUBJECT_AIRCRAFT,&subject); }

static const unsigned short *label(u32 language,u32 offset)
{
    (void)offset;
    static const unsigned short *const labels[]={u"Airplanes",u"飞机",u"飛機"};
    return labels[language];
}

static void bind(u32 first,u32 icon)
{
    subject.label=first;
    subject.icon=icon;
}

#define IMAGE(data) {0x100,sizeof(data),{0,0},data}
static const struct z72_icon_resource images[]={
    IMAGE(aircraft_wide_foreground),IMAGE(aircraft_wide_outline),IMAGE(aircraft_foreground),IMAGE(aircraft_outline)
};
static const unsigned short font_labels[]={0};
static const struct z72_menu_font font={glyphs,sizeof(glyphs)/sizeof(*glyphs),font_labels,1};
static const struct z72_menu_resources resources={
    .labels=1,.label=label,.icons=4,.images=images,.bind=bind,.menu_font=&font
};
extern const struct z72_diagnostics_source z72_aircraft_timing;
__attribute__((visibility("hidden"))) const struct z72_feature z72_aircraft_af={
    .diagnostics=&z72_aircraft_timing,
    .resources=&resources,.subject_af=&aircraft_detector,.prepare_hooks=register_subject,
    .settings_profiles=profiles
};
