/* SPDX-License-Identifier: MIT */
#ifndef Z72_PHOTO_AF_I_WHEEL_H
#define Z72_PHOTO_AF_I_WHEEL_H
enum {
    AF_I_WHEEL_EVENTS=30, AF_I_WHEEL_STATE=2,
    AF_I_WHEEL_OPTIONS=0xb1824b80u, AF_I_WHEEL_SCENE=0xb202f644u,
    AF_I_WHEEL_MODEL=0xb202ee24u, AF_I_WHEEL_FIRST_KEY=0x41, AF_I_WHEEL_LAST_KEY=0x44
};

static unsigned short af_i_wheel_icons[AF_I_CHOICES];
static z72_u32 af_i_wheel_titles[AF_I_CHOICES];
static z72_u32 af_i_wheel_count,af_i_wheel_index;
static z72_u32 wheel_ids[Z72_AF_CHOICES];

static z72_u32 af_i_wheel_active(void)
{
    return !WORD(0xb25519b8u) && AF_I_BYTE(AF_I_APP_STATE)==AF_I_WHEEL_STATE &&
        WORD(AF_I_WHEEL_MODEL+0x14)==(z72_u32)af_i_wheel_icons &&
        WORD(0xb1823aacu)==AF_I_WHEEL_SCENE;
}

static z72_u32 af_i_wheel_available(void)
{
    if (AF_I_BYTE(AF_I_APP_STATE) ||
        !af_i_photo_af_tile(CALL(0x10601e77u,z72_u32,void)())) return 0;
    return z72_photo_af_picker_available()!=0;
}

static z72_u32 af_i_wheel_gap(z72_u32 index)
{
    (void)index;
    return 0; /* The private wheel only contains selectable areas. */
}

static z72_u32 af_i_wheel_step(z72_u32 key,z72_u32 steps)
{
    if (!steps || !af_i_wheel_count) return 0;
    z72_u32 count=af_i_wheel_count,next=af_i_wheel_index;
    z72_u32 stride=key==0x41 || key==0x44 ? count-1 : 1;
    for (z72_u32 step=0;step<steps;++step) {
        next+=stride;
        if (next>=count) next-=count;
    }
    z72_u32 refresh_tile=next!=af_i_wheel_index;
    if (refresh_tile) {
        if (!z72_photo_af_select(wheel_ids[next])) return 0;
        af_i_wheel_index=next;
    }
    for (z72_u32 move=0;move<steps;++move)
        CALL(0x1058be99u,void,z72_u32)(key);
    CALL(0x1058b30bu,void,void)();
    /* Changing between an extension and its backing row may produce no
     * property event. Rebuild the visible tile under the open wheel. */
    if (refresh_tile) Z72_I_NATIVE_EVENT(2);
    CALL(0x105c2ad1u,void,z72_u32)(0);
    return 1;
}

static void af_i_wheel_open(z72_u32 key)
{
    /* Preserve Nikon's disabled rows and gaps when collapsing the subtypes. */
    z72_u32 focus=CALL(0x1063c7d5u,z72_u32,z72_u32)(0x56b),index=0;
    unsigned char count=0;
    CALL(0x10607509u,void,z72_u32,unsigned char *)(focus,&count);
    z72_u32 ids[Z72_AF_CHOICES],n=z72_photo_af_available_targets(ids);
    if (!count || count>AF_I_STOCK || !n ||
        !CALL(0x10606fc7u,z72_u32,z72_u32,z72_u32 *)(focus,&index) || index>=count) {
        CALL(0x105c44b7u,void,z72_u32)(key);
        return;
    }
    af_i_wheel_count=0;
    for (z72_u32 i=0;i<n;++i) {
        z72_u32 id=ids[i],base=100*z72_photo_af_native_area(id);
        int include=id>Z72_AF_NATIVE;
        for (z72_u32 r=0;r<count && !include;++r) {
            if (CALL(0x106075b1u,z72_u32,z72_u32)(r)) continue;
            if (WORD(AF_I_WHEEL_OPTIONS+r*8)-base<3u) include=1;
        }
        if (!include) continue;
        z72_u32 row=af_i_wheel_count++;
        wheel_ids[row]=id;
        af_i_wheel_icons[row]=(unsigned short)z72_photo_af_icon(id);
        af_i_wheel_titles[row]=z72_photo_af_name(id);
    }
    if (!af_i_wheel_count) {
        CALL(0x105c44b7u,void,z72_u32)(key);
        return;
    }
    af_i_wheel_index=z72_photo_af_index(wheel_ids,af_i_wheel_count);
    WORD(AF_I_APP_STATE+0x80)=af_i_wheel_index;
    CALL(0x105c2a01u,void,z72_u32)(4);
    CALL(0x105c73d3u,void,z72_u32,z72_u32,z72_u32,z72_u32,z72_u32)(
        0x105c73f7u,0,0,(z72_u32)af_i_wheel_gap,0);
    WORD(AF_I_APP_STATE+0x84)=1;
    CALL(0x105c2a5du,void,z72_u32,const unsigned short *,z72_u32,z72_u32)(
        af_i_wheel_count,af_i_wheel_icons,0,0);
    CALL(0x1058b8c7u,void,z72_u32)(AF_I_WHEEL_SCENE);
    CALL(0x105c2c37u,void,const z72_u32 *)(af_i_wheel_titles);
    if (key) af_i_wheel_step(key,1);
    else CALL(0x105c2ad1u,void,z72_u32)(0);
}

static z72_u32 af_i_wheel_input(z72_u32 key)
{
    if (af_i_wheel_active())
        return af_i_wheel_step(key,CALL(0x10542629u,z72_u32,void)());
    if (!CALL(0x10604b0du,z72_u32,void)()) return 0;

    /* Enter the same native dial state as the root key handler. The regular
     * i-menu close, display updates, and dial animation still own the scene. */
    WORD(AF_I_APP_STATE+0x38)=key;
    CALL(0x105c0245u,void,void)();
    AF_I_BYTE(AF_I_APP_STATE)=AF_I_WHEEL_STATE;
    CALL(0x106b91a1u,void,z72_u32)(0x5f);
    CALL(0x1053ca5du,void,z72_u32,z72_u32)(0,0x100);
    for (z72_u32 display=0;display<2;++display) {
        CALL(0x1060d03fu,void,z72_u32)(display);
        CALL(0x105c07a3u,void,void)();
    }
    CALL(0x1060d03fu,void,z72_u32)(0);
    CALL(0x105c72ddu,void,void)();
    if (CALL(0x104a96ffu,z72_u32,void)()) WORD(AF_I_APP_STATE+0x38)=0;
    af_i_wheel_open(WORD(AF_I_APP_STATE+0x38));
    if (CALL(0x104a96ffu,z72_u32,void)()) {
        const void *model=CALL(0x104a9721u,const void *,z72_u32)(3);
        af_i_copy((void *)0xb12b6880u,model,0x50);
        WORD(AF_I_APP_STATE+0x8c)=CALL(0x104a9721u,z72_u32,z72_u32)(4);
    }
    CALL(0x1060d03fu,void,z72_u32)(0);
    return 0;
}

#define AF_I_WHEEL_KEY(key) \
    static z72_u32 af_i_wheel_##key(void) { return af_i_wheel_input(0x##key); }
AF_I_WHEEL_KEY(41)
AF_I_WHEEL_KEY(42)
AF_I_WHEEL_KEY(43)
AF_I_WHEEL_KEY(44)
#undef AF_I_WHEEL_KEY

#endif
