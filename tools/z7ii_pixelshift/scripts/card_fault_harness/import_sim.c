/* SPDX-License-Identifier: MIT */
/* The real import.c for card_sim.c, with its camera services replaced. Env, besides those of
 * link_sim.c: HARNESS_BUSY=1 the camera is never idle; HARNESS_TOUCH=n the shutter is touched
 * at the n-th idle poll of a save; HARNESS_PIECES=n directory records per callback. */
#include <stdio.h>
#include <stdlib.h>

#define MERGE_LINK_PLATFORM
static char link_ready_drive(unsigned card) { return (char)('A'+card); }
static int link_powering_off(void) { return getenv("HARNESS_POWEROFF")!=0; }
static int link_merge_waiting(void) { return getenv("HARNESS_MERGING")!=0; }
static void link_sleep(unsigned milliseconds) { (void)milliseconds; }
static int link_merge_active(void) { return getenv("HARNESS_MERGING")!=0; }

#define MERGE_IMPORT_PLATFORM
enum { IMPORT_USB_HOST=1 };
static unsigned import_usb_state(void) { return 0; }
static void import_stay_awake(void) {}
static unsigned import_camera_busy(void);

#include "pm/import.c"

static unsigned import_camera_busy(void)
{
    static unsigned polls,touch;
    if (getenv("HARNESS_BUSY")) return 3;
    const char *e=getenv("HARNESS_TOUCH");
    if (e) touch=(unsigned)strtoul(e,0,0);
    if (touch && ++polls==touch) merge_import_touch(0x1022aa83u);
    /* The timer callback of the input dispatcher is no touch. */
    merge_import_touch(0x103eaab7u);
    return 0;
}

int import_sim_pending(void) { return !halted && (cards[0].pending || cards[1].pending); }
void import_sim_report(void)
{
    printf("adopted=%u found=%u imported=%u skipped=%u failure=%u halted=%u cancels=%u\n",
           adopted,found,imported,skipped,failure,halted,cancels);
}
