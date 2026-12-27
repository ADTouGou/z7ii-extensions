/* SPDX-License-Identifier: MIT */
#include "grid.h"
#include "display_state.h"
#include "lcd_presets.h"
#include "extension_settings.h"
#include "inline_call.h"

typedef z72_u32 u32;
#define CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))
static u32 selected_style;
static u32 startup_refresh,output_before;

static int valid(u32 style) { return style<GRID_STYLE_COUNT; }
static struct extension_settings_file config=Z72_EXTENSION_SETTINGS("GRIDDEV",0x31445247u,valid);

u32 grid_style(void) { return __atomic_load_n(&selected_style,__ATOMIC_ACQUIRE); }

u32 z72_lcd_default_grid(void)
{
    return CALL(0x1063c7d5u,u32,u32)(0x112d)==1 ? grid_style() : GRID_OFF;
}

int grid_save(u32 style)
{
    if (!extension_settings_save(&config,style)) return 0;
    __atomic_store_n(&selected_style,style,__ATOMIC_RELEASE);
    return 1;
}

static void restore(void)
{
    int saved=extension_settings_select(&config);
    u32 style=GRID_OFF;
    /* d12 is the camera's persistent visibility switch. Without a saved
     * custom style, preserve its ordinary 4x4 grid when it is enabled. */
    if (CALL(0x1063c7d5u,u32,u32)(0x112d)==1)
        style=saved>GRID_OFF ? (u32)saved : GRID_FOUR;
    __atomic_store_n(&selected_style,style,__ATOMIC_RELEASE);
    startup_refresh=style>GRID_FOUR;
}

/* Round line positions to even pixels for both forms of the grid. */
struct spacing { unsigned short first,step,lines; };
static struct spacing spacing(u32 span,u32 style)
{
    if (style==GRID_FOUR || style==GRID_TWO) {
        u32 step=style==GRID_FOUR ? ((span+4)/8)*2 : ((span+2)/4)*2;
        return (struct spacing){step,step,style==GRID_FOUR ? 3 : 1};
    }
    u32 first=style==GRID_THIRDS ? ((span+3)/6)*2 : ((span*25033u+65536u)>>17)*2;
    return (struct spacing){first,(span-2*first)&~1u,2};
}

/* C 1.70 registers the grid before deciding whether to send a batch.
 * 0x105afe6c normalizes two runs of lines, then 0x10636846 branches to
 * 0x1068f3fe to copy 32 bytes into layer 4. Keep the native scratch
 * buffer intact for the next output, including an attached HDMI display. */
struct grid_run {
    unsigned short x,y;
    u32 span;
    unsigned short step,lines;
};
struct grid_layer { struct grid_run horizontal,vertical; u32 paint[2]; };
_Static_assert(sizeof(struct grid_layer)==32,"C 1.70 grid layer");
static const struct z72_inline_site register_site={
    .site=0x10636846u,.original=0xbddaf058u,.continuation=0xbe03f058u,.island=0x100ffba8u
};
static enum z72_inline_result register_hook;
static u32 registered[2];

static u32 register_grid(u32 output,const struct grid_layer *stock)
{
    struct grid_layer layer;
    u32 style=Z72_LCD_GRID_FOLLOW;
    if ((output==Z72_LCD_OUTPUT || output==Z72_EVF_OUTPUT) &&
        Z72_DISPLAY_WORD(0xb25519b8u)==1 && output==z72_settled_output()) {
        int overlays=z72_lcd_preset_overlays();
        style=z72_lcd_grid_style(overlays);
        if (overlays!=Z72_LCD_NATIVE && style==Z72_LCD_GRID_FOLLOW) style=grid_style();
        u32 w=stock->horizontal.span,h=stock->vertical.span;
        if (style>GRID_FOUR && style<=GRID_TWO && w>=8 && h>=8 && w<=65535 && h<=65535) {
            layer=*stock;
            struct spacing x=spacing(w,style),y=spacing(h,style);
            layer.horizontal.y=layer.vertical.y+y.first;
            layer.horizontal.step=y.step;
            layer.horizontal.lines=y.lines;
            layer.vertical.x=layer.horizontal.x+x.first;
            layer.vertical.step=x.step;
            layer.vertical.lines=x.lines;
            stock=&layer;
        }
    }
    u32 result=CALL(0x1068f3ffu,u32,u32,const struct grid_layer *)(output,stock);
    if (output==Z72_LCD_OUTPUT || output==Z72_EVF_OUTPUT)
        __atomic_store_n(&registered[output==Z72_EVF_OUTPUT],style,__ATOMIC_RELEASE);
    return result;
}

/* The packet already contains the stock viewport, clipping and line color.
 * Only move its interior lines. The rectangle endpoints remain unchanged,
 * making repeated processing of a queued packet idempotent.
 */
static z72_u32 grid_transform(void *descriptor,z72_u32 style)
{
    unsigned char *p=descriptor;
    unsigned short *v=descriptor;
    if(style==GRID_OFF || style>GRID_TWO) return 0;
    if(style==GRID_FOUR && p[0x12]==3 && p[0x1e]==3) return 0;
    z72_u32 x=v[0x14/2], y=v[0x22/2];
    z72_u32 right=v[0x18/2], bottom=v[0x26/2];
    if(right<=x || bottom<=y || v[0x1a/2]<v[0x16/2] || v[0x24/2]<v[0x20/2]) return 0;
    z72_u32 width=right-x, height=bottom-y;
    z72_u32 horizontal_thickness=v[0x1a/2]-v[0x16/2];
    z72_u32 vertical_thickness=v[0x24/2]-v[0x20/2];
    if(width<8 || height<8) return 0;
    struct spacing horizontal=spacing(height,style),vertical=spacing(width,style);
    u32 first_x=vertical.first,first_y=horizontal.first;
    if(x+first_x+vertical_thickness>right || y+first_y+horizontal_thickness>bottom)
        return 0;
    v[0x16/2]=(unsigned short)(y+first_y);
    v[0x1a/2]=(unsigned short)(y+first_y+horizontal_thickness);
    v[0x20/2]=(unsigned short)(x+first_x);
    v[0x24/2]=(unsigned short)(x+first_x+vertical_thickness);
    v[0x10/2]=horizontal.step;
    v[0x1c/2]=vertical.step;
    p[0x12]=horizontal.lines;
    p[0x1e]=vertical.lines;
    return 1;
}


static int ram(u32 address,u32 size)
{
    return !(address&3u) && address>=0xb0000000u && address<=0xc0000000u-size;
}

static void observe_packet(enum z72_display_channel channel,void *message)
{
    if (!ram((u32)message,24)) return;
    u32 command=0x42061004u;
    if (channel==Z72_DISPLAY_SECONDARY) {
        u32 mode=Z72_DISPLAY_BYTE(0xb180854cu);
        if (mode>1) return;
        command=mode ? 0x42062004u : 0x42060004u;
    }
    const u32 *msg=message;
    if ((msg[4]!=command && msg[4]!=command+1) || !ram(msg[5],8)) return;
    const u32 *batch=(const u32 *)msg[5];
    const u32 count=batch[0];
    if (!count || count>5 || !ram(batch[1],count*8)) return;
    const u32 *entries=(const u32 *)batch[1];
    u32 style=grid_style();
    if (channel==Z72_DISPLAY_SECONDARY &&
        z72_settled_output()==(command==0x42062004u ? Z72_EVF_OUTPUT : Z72_LCD_OUTPUT)) {
        u32 local=z72_lcd_grid_style(z72_lcd_preset_overlays());
        if (local!=Z72_LCD_GRID_FOLLOW) style=local;
    }
    for (u32 i=0;i<count;++i) {
        if ((entries[2*i]&255u)==4 && ram(entries[2*i+1],48))
            grid_transform((void *)entries[2*i+1],style);
    }
}

static void before_live(void)
{
    if (register_hook==Z72_INLINE_BUSY && Z72_DISPLAY_WORD(0xb25519b8u)==1 &&
        z72_lcd_preset_overlays()!=Z72_LCD_NATIVE)
        register_hook=z72_inline_entry_install(&register_site,(u32)register_grid);
    output_before=Z72_DISPLAY_WORD(Z72_ACTIVE_OUTPUT_BITS);
}

/* Each output owns its layer 4. Restore the native style on that same
 * output when the user changes to a page that follows d12. */
static int update_preset_grid(void)
{
    static struct layer { u32 style,origin,size; } layers[2]={
        {.style=Z72_LCD_GRID_FOLLOW},{.style=Z72_LCD_GRID_FOLLOW}
    };
    u32 output=z72_settled_output();
    if (!output || (output_before&7u)!=output ||
        output_before!=Z72_DISPLAY_WORD(Z72_ACTIVE_OUTPUT_BITS)) return 0;
    struct layer *last=&layers[output==Z72_EVF_OUTPUT];
    int overlays=z72_lcd_preset_overlays();
    u32 style=z72_lcd_grid_style(overlays);
    int owned=style!=Z72_LCD_GRID_FOLLOW;
    /* A menu or mode transition can rebuild the stock layer without
     * changing viewport dimensions or the saved DISP style. */
    int stale=register_hook==Z72_INLINE_READY && Z72_DISPLAY_WORD(0xb25519b8u)==1 &&
        overlays!=Z72_LCD_NATIVE &&
        __atomic_load_n(&registered[output==Z72_EVF_OUTPUT],__ATOMIC_ACQUIRE)!=(owned ? style : grid_style());
    if (!owned && last->style==style && !stale) return 0;
    u32 origin=Z72_DISPLAY_WORD(0xb23cd1d0u),size=Z72_DISPLAY_WORD(0xb23cd1d4u);
    u32 enabled=owned ? style!=GRID_OFF : CALL(0x1063c7d5u,u32,u32)(0x112d)==1;
    u32 visible=!!CALL(0x10636669u,u32,u32,u32)(output,4);
    if (enabled!=visible || (enabled && (stale || last->style!=style || last->origin!=origin || last->size!=size))) {
        if (CALL(0x10631947u,u32,void)()!=output || CALL(0x106316d5u,u32,void)()!=output ||
            z72_settled_output()!=output || z72_display_work_pending() ||
            !CALL(0x105afeebu,u32,void)() || CALL(0x106200e7u,u32,void)() ||
            CALL(0x1061dd6du,u32,u32)(0x2b) || CALL(0x1061dd6du,u32,u32)(0x89) ||
            (enabled && !CALL(0x105afe6du,u32,u32)(output==Z72_LCD_OUTPUT ? 0u : 2u)) ||
            (enabled!=visible && !CALL(0x1063644bu,u32,u32,u32,u32)(output,4,enabled))) return owned;
    }
    last->style=style; last->origin=origin; last->size=size;
    return owned;
}

static void after_live(void)
{
    if (update_preset_grid()) return;
    if (!startup_refresh || output_before!=Z72_DISPLAY_WORD(Z72_ACTIVE_OUTPUT_BITS)) return;
    const u32 output=z72_active_photo_output();
    if (!output) return;
    if (grid_style()<=GRID_FOUR) {
        startup_refresh=0;
        return;
    }
    /* Refresh the already visible stock layer once the eye sensor has
     * settled. A busy or failed registration is retried on a later GUI pass. */
    if (Z72_DISPLAY_BYTE(0xb180854cu)!=(output==Z72_EVF_OUTPUT) ||
        CALL(0x10631947u,u32,void)()!=output || CALL(0x106316d5u,u32,void)()!=output ||
        Z72_DISPLAY_WORD(0xb1d17df0u) || z72_display_work_pending() ||
        CALL(0x106200e7u,u32,void)() || !CALL(0x105b0105u,u32,void)()) return;
    if (!CALL(0x10636669u,u32,u32,u32)(output,4) ||
        CALL(0x105afe6du,u32,u32)(output==Z72_LCD_OUTPUT ? 0u : 2u))
        startup_refresh=0;
}

__attribute__((visibility("hidden"))) const struct z72_feature z72_framing_grid={
    .resources=&grid_resources,.prepare_hooks=grid_menu_prepare,.install_hooks=grid_menu_publish,
    .load_settings=restore,.before_display_packet=observe_packet,.update_live=before_live,.after_live=after_live
};
