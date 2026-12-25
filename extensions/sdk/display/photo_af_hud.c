/* SPDX-License-Identifier: MIT */
#include "photo_af.h"
#include "display_state.h"
typedef z72_u32 u32;
#define WORD Z72_DISPLAY_WORD
#define BYTE Z72_DISPLAY_BYTE
#define HALF(a) (*(volatile unsigned short *)(a))
#define CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))

enum {
    AF_ICON_PAINTER=0x10650bd1u, AF_HUD_AF=0xb181dedcu, AF_HUD_CONTROL=0xb181de7cu,
    FOCUS_CONTROL=0xb181ddecu, AF_HUD_SNAPSHOT=0xb202be70u, AF_DIAL_MODE=0xb1811ee9u,
    LCD_ROOT=0xb202ce28u, EVF_ROOT=0xb202cfb8u,
    AF_WIDTH=50, AF_HEIGHT=36, BADGE=28, GAP=2, SHIFT=(BADGE+GAP)/2,
    LCD_PANEL=863u|(156u<<16)
};

int z72_photo_af_hud_ready(void)
{
    return WORD(0x1094aa30u)==AF_HUD_AF && WORD(0x10949b3cu)==0x10523a87u &&
        WORD(AF_HUD_AF+0x2c)==AF_HUD_CONTROL && BYTE(AF_HUD_AF+0x28)==2;
}

/* The controller reuses its two widgets, but each output retains its pixels. */
struct af_canvas { u32 object,foreground,badge,position; };
static struct af_canvas painted[2];
static u32 foreground,outline_id,subject,output_before,previous_output;

static int hud_context(void)
{
    u32 op=BYTE(AF_HUD_SNAPSHOT);
    if (op && op!=2 && op!=5 && !(op==0xb && BYTE(AF_DIAL_MODE)==12)) return 0;
    u32 menu=BYTE(0xb1824f0cu),playback=BYTE(0xb1828174u);
    return !WORD(0xb25519b8u) && !BYTE(0xb1821b18u) && WORD(0xb202f728u)==0xb1821b1cu &&
        !HALF(0xb202c016u) && !WORD(0xb181dabcu) &&
        !(menu>=1 && menu<=3) && !(playback>=1 && playback<=3);
}

/* The widgets move to the other root before their rectangles change. LCD
 * coordinates on the EVF would put the AF icon across the focal readout. */
static u32 strip_output(u32 position)
{
    if (position==(352u|(2u<<16)) || position==LCD_PANEL) return Z72_LCD_OUTPUT;
    if (position==(644u|(10u<<16)) || position==(644u|(94u<<16))) return Z72_EVF_OUTPUT;
    return 0;
}

static int current_strip(u32 root,u32 position)
{
    u32 output=root==EVF_ROOT ? Z72_EVF_OUTPUT : Z72_LCD_OUTPUT;
    return z72_settled_output()==output && strip_output(position)==output;
}

static int bitmap(u32 object,u32 root,u32 painter)
{
    if (!object || WORD(object+0x48)!=root || WORD(object+0xc)) return 0;
    u32 fn=WORD(object+0x4c);
    return fn==AF_ICON_PAINTER || fn==painter;
}

static void clear_area(u32 object,u32 position,int pair)
{
    u32 rect[24];
    for (u32 i=0;i<24;++i) rect[i]=WORD(object+4*i);
    rect[1]=rect[3]=6;
    rect[2]=0;
    rect[4]=position-(pair ? SHIFT : 0);
    rect[5]=position+AF_WIDTH+(pair ? SHIFT : 0)+(AF_HEIGHT<<16);
    rect[10]=1;
    rect[13]=2;
    rect[14]=0;
    rect[17]=1;
    CALL(0x106eefb3u,void,u32 *)(rect);
}

/* Paint synchronous copies. Keep Nikon's geometry, original area/subject
 * IDs, alternate bitmap and highlight state intact for the next update. */
static void draw_sprite(u32 object,u32 resource,u32 position,u32 extent,int rgba)
{
    u32 copy[0x140/4];
    for (u32 i=0;i<sizeof(copy)/sizeof(*copy);++i) copy[i]=WORD(object+4*i);
    copy[2]=resource;
    copy[4]=copy[0x98/4]=position;
    copy[5]=copy[0x9c/4]=position+extent;
    copy[0xe4/4]=0;
    copy[0x44/4]=1;
    if (rgba) {
        copy[0x34/4]=copy[0x3c/4]=2;
        copy[0x38/4]=0xffffffffu;
        copy[0x40/4]=0;
    }
    CALL(AF_ICON_PAINTER,void,u32 *)(copy);
}

static void af_hud_paint(u32 object)
{
    u32 outline=WORD(AF_HUD_CONTROL+0x24),icon=WORD(AF_HUD_CONTROL+0x54);
    u32 root=WORD(object+0x48),painter=(u32)af_hud_paint;
    if ((root!=LCD_ROOT && root!=EVF_ROOT) || (object!=outline && object!=icon) ||
        WORD(object+0xc)) {
        CALL(AF_ICON_PAINTER,void,u32)(object);
        return;
    }
    if (!WORD(object+0x44)) return;
    struct af_canvas *last=&painted[root==EVF_ROOT];
    u32 position=WORD(object+0x10)-(object==icon ? 0x20002u : 0u);
    if (!current_strip(root,position)) {
        last->object=0;
        /* Never fall back to drawing a known strip on the other surface.
         * Leave unrelated layouts such as the information panel to Nikon. */
        if (!strip_output(position)) CALL(AF_ICON_PAINTER,void,u32)(object);
        return;
    }
    if (!bitmap(icon,root,painter) || WORD(icon+0x4c)!=painter ||
        WORD(icon+0x10)!=position+0x20002u) return;
    int visible=WORD(icon+0x28) && foreground && hud_context() &&
        WORD(icon+0x14)-WORD(icon+0x10)==(46u|(32u<<16));
    if (last->badge && (!visible || last->position!=position)) {
        clear_area(icon,last->position,1);
        last->badge=0;
    }
    if (!visible) {
        last->foreground=0;
        CALL(AF_ICON_PAINTER,void,u32)(object);
        return;
    }
    /* On the EVF the outline can be disabled or still belong to the LCD.
     * Its old bitmap ID must never veto the current foreground. */
    u32 badge=position==LCD_PANEL ? 0 : subject;
    clear_area(icon,position,badge || last->badge);
    u32 left=position-(badge ? SHIFT : 0);
    if (bitmap(outline,root,painter) && WORD(outline+0x4c)==painter && WORD(outline+0x10)==position) {
        if (WORD(outline+0x28))
            draw_sprite(outline,outline_id,left,AF_WIDTH|(AF_HEIGHT<<16),0);
        WORD(outline+0x44)=0;
    }
    draw_sprite(icon,foreground,left+(2u|(2u<<16)),46u|(32u<<16),0);
    if (badge)
        draw_sprite(icon,badge,left+AF_WIDTH+GAP+(((AF_HEIGHT-BADGE)/2)<<16),BADGE|(BADGE<<16),1);
    WORD(icon+0x44)=0;
    *last=(struct af_canvas){icon,foreground,badge,position};
}

static int bind_area(u32 output)
{
    if (!output || !hud_context()) return 0;
    u32 outline=WORD(AF_HUD_CONTROL+0x24),icon=WORD(AF_HUD_CONTROL+0x54);
    u32 root=output==Z72_LCD_OUTPUT ? LCD_ROOT : EVF_ROOT;
    u32 painter=(u32)af_hud_paint;
    if (!bitmap(icon,root,painter)) return 0;
    u32 position=WORD(icon+0x10)-0x20002u;
    if (!current_strip(root,position) || WORD(icon+0x14)-WORD(icon+0x10)!=(46u|(32u<<16)))
        return 0;
    /* At startup the outline may be an uninitialized slot or a native
     * clearing rectangle. Only take ownership of an actual matching bitmap. */
    int with_outline=bitmap(outline,root,painter) && WORD(outline+0x10)==position;
    struct af_canvas *last=&painted[output==Z72_EVF_OUTPUT];
    if (!foreground || !WORD(icon+0x28)) {
        if (!last->badge && !last->foreground) return 0;
    } else if (WORD(icon+0x4c)==painter && (!with_outline || WORD(outline+0x4c)==painter) &&
               last->object==icon && last->foreground==foreground && last->position==position &&
               last->badge==(position==LCD_PANEL ? 0 : subject)) return 0;
    WORD(icon+0x4c)=painter;
    WORD(icon+0x44)=1;
    if (with_outline) {
        WORD(outline+0x4c)=painter;
        WORD(outline+0x44)=1;
    }
    WORD(root+0x44)=1;
    return 1;
}

/* The native renderer may create or replace either widget during an
 * update. Bind the finished pair before this very first draw, including
 * batches outside the regular live update. Never submit from the painter. */
void z72_photo_af_hud_prepare_draw(u32 root)
{
    u32 output=z72_settled_output();
    if (!output || root!=(output==Z72_LCD_OUTPUT ? LCD_ROOT : EVF_ROOT)) return;
    /* A full strip refresh can erase an unchanged AF pair. Join the focus
     * mode repaint in this batch without requesting another GUI pass. */
    u32 focus=WORD(FOCUS_CONTROL+0x54);
    if (focus && WORD(focus+0x48)==root && WORD(focus+0x44) && WORD(focus+0x28))
        painted[output==Z72_EVF_OUTPUT].object=0;
    bind_area(output);
}

void z72_photo_af_hud_before(void)
{
    output_before=z72_settled_output();
    u32 area=z72_photo_af_sync_icon();
    foreground=area && z72_photo_af_picker_available() ? area : 0;
    outline_id=z72_photo_af_outline(foreground);
    subject=foreground ? z72_af_detection_icon() : 0;
    if (output_before && previous_output!=output_before)
        painted[output_before==Z72_EVF_OUTPUT].object=0;
    previous_output=output_before;
    /* Include area-only changes (Wide L to C1 to C2) in the normal batch. */
    if (z72_photo_af_count()) bind_area(output_before);
}

void z72_photo_af_hud_after(void)
{
    /* A native layout rebuild may have replaced the widgets during this pass. */
    u32 output=z72_settled_output();
    if (!z72_photo_af_count() || output!=output_before || !bind_area(output)) return;
    if (!z72_display_work_pending() && CALL(0x1052336bu,u32,void)() &&
        z72_settled_output()==output && CALL(0x1052273fu,u32,void)() &&
        !z72_display_work_pending())
        CALL(0x105218bbu,void,void)();
}
