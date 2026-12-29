/* SPDX-License-Identifier: MIT */
/* The real link.c for card_sim.c, with its camera services replaced. Env: HARNESS_POWEROFF,
 * HARNESS_MERGING=1 (a merge is writing). The card generation and handle are the variables
 * below, changed by card_sim.c to model a card swap. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#define MERGE_LINK_PLATFORM
static char link_ready_drive(unsigned card) { return (char)('A'+card); }
static int link_powering_off(void) { return getenv("HARNESS_POWEROFF")!=0; }
static int link_merge_active(void) { return getenv("HARNESS_MERGING")!=0; }
static void link_sleep(unsigned milliseconds) { (void)milliseconds; }
static int link_start_task(void (*worker)(void *)) { (void)worker; return 1; }

#include "pm/link.c"

unsigned link_sim_generation[2];
enum z72_inline_result z72_card_watch_install(void) { return Z72_INLINE_READY; }
int z72_card_watch_ready(void) { return 1; }
z72_u32 z72_card_handle(z72_u32 card) { return 0x1000u+card; }
z72_u32 z72_card_generation(z72_u32 card) { return link_sim_generation[card&1u]; }

/* The module card is B. */
char extension_settings_module_drive(void) { return 'B'; }
int extension_settings_directory_ready(char drive) { return drive=='B'; }
char *extension_settings_path(char path[Z72_SETTINGS_PATH_BYTES],const char *name,const char suffix[3])
{
    snprintf(path,Z72_SETTINGS_PATH_BYTES,"B:\\EXTENSIONS\\%s.%.3s",name,suffix);
    return path+14;
}

/* One pass of the link worker task. */
void link_sim_step(void) { link_step(); }
unsigned link_sim_links(void) { return links; }
