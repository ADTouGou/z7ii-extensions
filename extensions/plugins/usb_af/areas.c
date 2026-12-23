/* SPDX-License-Identifier: MIT */
#include "usb_af.h"
#include "features.h"
#include "extension_settings.h"
#include "../custom_wide_af/subject.h"
#include "icons.h"

typedef z72_u32 u32;
enum { USB_SAVED_WIDE=6, USB_SAVED_AUTO=7, USB_MODE_MASK=7 };
static int valid(u32 value)
{
    /* Earlier USBAF files also stored C1/C2 and five two-bit f2 assignments. */
    u32 mode=value&USB_MODE_MASK;
    return !(value>>15) && (!mode || mode==USB_SAVED_WIDE || mode==USB_SAVED_AUTO);
}
static struct extension_settings_file cfg=Z72_EXTENSION_SETTINGS("USBAF",0x31414655u,valid);

static struct wide_subject_provider subject={
    .prepare=z72_usb_af_prepare,.detector=&usb_detector
};

/* Import older combined-area selections only when AFDETECT is absent. */
static void legacy(const u32 *words,u32 count)
{
    (void)count;
    subject.legacy_area=(words[0]&USB_MODE_MASK)==USB_SAVED_WIDE ? 4 :
                        (words[0]&USB_MODE_MASK)==USB_SAVED_AUTO ? 6 : 0;
}

static const u32 defaults[]={0};
static const struct extension_settings_profile profiles[]={
    {.file=&cfg,.defaults=defaults,.count=1,.apply=legacy,.user_slot_selection_mask=USB_MODE_MASK},
    {0},
};
static int register_subject(void) { return wide_register_subject(WIDE_SUBJECT_USB,&subject); }

static const unsigned short *label(u32 language,u32 offset)
{
    (void)offset;
    static const unsigned short *const labels[]={u"External recognition",u"外接识别",u"外接識別"};
    return labels[language];
}

static void bind(u32 first,u32 icon)
{
    subject.label=first;
    subject.icon=icon;
}

#define IMAGE(data) {0x100,sizeof(data),{0,0},data}
static const struct z72_icon_resource images[]={
    IMAGE(usb_wide_foreground),IMAGE(usb_wide_outline),IMAGE(usb_auto_foreground),IMAGE(usb_auto_outline)
};
static const struct z72_menu_resources resources={.labels=1,.label=label,.icons=4,.images=images,.bind=bind};

__attribute__((visibility("hidden"))) const struct z72_feature z72_usb_af={
    .resources=&resources,.prepare_hooks=register_subject,.settings_profiles=profiles,
    .subject_af=&usb_detector
};
