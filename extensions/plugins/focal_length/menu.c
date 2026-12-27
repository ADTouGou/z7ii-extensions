/* SPDX-License-Identifier: MIT */
#include "focal.h"
#include "lcd_presets.h"

int focal_enabled(void) { return (z72_lcd_display_options()&Z72_LCD_FOCAL)!=0; }

__attribute__((visibility("hidden"))) const struct z72_feature z72_focal_length={
    .prepare_hooks=focal_ready,
    .update_live=focal_before_live,.after_live=focal_after_live
};
