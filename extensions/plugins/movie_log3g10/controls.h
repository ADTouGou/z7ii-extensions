/* SPDX-License-Identifier: MIT */
#include "status_icons.h"

static u32 icon_base,claimed_key;
enum { LOG_MODE,LOG_SPLIT };
enum { TITLE,RECORDING,SPLITTING,OFF_LABEL,NLOG_LABEL,L3G10_LABEL,SLOG3_LABEL,FLOG2_LABEL,
       SINGLE,GB4,GB8,GB16,GB32,LABEL_COUNT };
static const struct z72_movie_option fields[]={
    {RECORDING,5,{OFF_LABEL,NLOG_LABEL,L3G10_LABEL,SLOG3_LABEL,FLOG2_LABEL}},
    {SPLITTING,5,{SINGLE,GB4,GB8,GB16,GB32}},
};
static const unsigned short *menu_label(u32 language,u32 label)
{
    static const unsigned short *const names[3][LABEL_COUNT]={
        {u"Tone Mode",u"Log recording",u"File splitting (GiB)",
         u"OFF",u"N-Log",u"Log3G10",u"S-Log3",u"F-Log2",
         u"No splitting",u"4 GiB",u"8 GiB",u"16 GiB",u"32 GiB"},
        {u"\u8272\u8c03\u6a21\u5f0f",u"Log \u89c6\u9891\u5f55\u5236",u"\u6587\u4ef6\u5206\u6bb5 (GiB)",
         u"OFF",u"N-Log",u"Log3G10",u"S-Log3",u"F-Log2",
         u"\u4e0d\u5206\u6bb5",u"4 GiB",u"8 GiB",u"16 GiB",u"32 GiB"},
        {u"\u8272\u8abf\u6a21\u5f0f",u"Log \u5f71\u7247\u9304\u88fd",u"\u6a94\u6848\u5206\u6bb5 (GiB)",
         u"OFF",u"N-Log",u"Log3G10",u"S-Log3",u"F-Log2",
         u"\u4e0d\u5206\u6bb5",u"4 GiB",u"8 GiB",u"16 GiB",u"32 GiB"},
    };
    return names[language][label];
}

/* bit 0: enable, bits 1..3: split choice (0..4),
 * bits 4..5: 0=Log3G10, 1=N-Log, 2=S-Log3, 3=F-Log2 */
static int valid_choice(u32 value)
{
    return ((value>>1)&7u)<fields[LOG_SPLIT].count && !(value&~0x3fu);
}
static struct extension_settings_file settings=Z72_EXTENSION_SETTINGS("LOG3G10",0x3147334cu,valid_choice);

static int enabled(void) { return load(&l3g10_done_enabled)!=0; }

static int enable_capture(void)
{
    /* Log, N-Log and RAW own the same exclusive encoder / capture resource. */
    if (encoder_pending || !z72_movie_mode_claim(Z72_MOVIE_LOG3G10)) {
        publish(&enable_err,2u);
        return 0;
    }
    if (z72_raw_input_install()!=Z72_INLINE_READY) {
        publish(&enable_err,3u);
        goto failed;
    }
    if (!start_worker(&producer,capture_worker,1u) ||
        !start_worker(&writer,card_worker,2u)) {
        publish(&enable_err,4u);
        goto failed;
    }
    if (!install()) {
        publish(&enable_err,5u);
        goto failed;
    }
    updates=previous=stable=0;
    publish(&table_match,0);
    publish(&wait_count,0);
    publish(&failed,0);
    publish(&enable_err,0);
    publish(&stage,WARM);
    publish(&l3g10_done_enabled,1);
    return 1;
failed:
    z72_movie_mode_release(Z72_MOVIE_LOG3G10);
    return 0;
}

static int disable_capture(void)
{
    if (encoder_pending || !uninstall()) return 0;
    publish(&stage,IDLE);
    z72_movie_mode_release(Z72_MOVIE_LOG3G10);
    return 1;
}

/* lut_override: 0=N-Log, 1=Log3G10, 2=S-Log3, 3=F-Log2 */
static u32 decode_curve(u32 saved)
{
    static const unsigned char map[4]={1u,0u,2u,3u};
    if (!LOG3G10_LUT_CALIBRATED) return 0u;
    return map[(saved>>4)&3u];
}

static u32 encode_curve(u32 curve)
{
    static const unsigned char map[4]={1u,0u,2u,3u};
    return (curve<=3u ? (u32)map[curve] : 1u)<<4;
}

static void load_choice(void)
{
    const int saved=extension_settings_select(&settings);
    if (saved<0) return;
    publish(&split_choice,((u32)saved>>1)&7u);
    publish(&lut_override,decode_curve((u32)saved));
    if (saved&1) {
        if (WORD(GRAPH+4u) || BYTE(0xb1811788u) || BYTE(0xb181176cu)) {
            publish(&enable_err,1u);
            publish(&deferred_enable,1u);
        } else if (!enable_capture() && load(&enable_err)!=2u) {
            publish(&deferred_enable,1u);
        }
    }
}

static void try_deferred_enable(void)
{
    if (!load(&deferred_enable)) return;
    if (enabled()) {
        publish(&deferred_enable,0);
        return;
    }
    if (load(&session)!=OFF || WORD(GRAPH+4u) || BYTE(0xb1811788u) || BYTE(0xb181176cu))
        return;
    publish(&deferred_enable,0);
    enable_capture();
}

/* Menu rows: 0=OFF, 1=N-Log, 2=Log3G10, 3=S-Log3, 4=F-Log2 */
static u32 selection(u32 field)
{
    if (field==LOG_MODE) {
        if (!enabled()) return 0u;
        const u32 curve=load(&lut_override);
        return 1u+(curve<=3u ? curve : 0u);
    }
    return load(&split_choice);
}

static int save_choice(u32 field,u32 row)
{
    if (field>LOG_SPLIT || row>=fields[field].count) return 0;
    const int on=field==LOG_MODE ? (row!=0u) : enabled();
    const u32 split=field==LOG_SPLIT ? row : load(&split_choice);
    const u32 curve=field==LOG_MODE
        ? ((row>=1u && LOG3G10_LUT_CALIBRATED) ? (row-1u) : 0u)
        : load(&lut_override);
    const int toggle=on!=enabled();
    publish(&deferred_enable,0);
    if (load(&session)!=OFF || WORD(GRAPH+4u) || BYTE(0xb1811788u) || BYTE(0xb181176cu)) {
        publish(&enable_err,1u);
        return 0;
    }
    if (toggle && !(on ? enable_capture() : disable_capture())) {
        if (!on && !load(&enable_err)) publish(&enable_err,5u);
        return 0;
    }
    const u32 encoded=encode_curve(curve)|(split<<1)|(u32)on;
    if (!extension_settings_save(&settings,encoded)) {
        if (toggle) {
            if (on) disable_capture();
            else enable_capture();
        }
        publish(&enable_err,6u);
        return 0;
    }
    publish(&enable_err,0);
    publish(&split_choice,split);
    publish(&lut_override,curve);
    return 1;
}

/* Consume the physical REC edge before C 1.70 can switch graph 6 to
 * native MOV capture. Retain the key through release, including a hold. */
static void clear_raw_key(u32 *packet,u32 offset,u32 mask)
{
    u32 *group=packet+offset/4u;
    for (u32 i=0;i<5u;++i) group[i]&=~mask;
}

static void input(u32 packet)
{
    enum { REC=4, MONITOR_OFF=0x2cu, MONITOR_MASK=0x00040000u };
    if (packet && load(&l3g10_done_enabled))
        clear_raw_key((u32 *)packet,MONITOR_OFF,MONITOR_MASK);
    const int down=z72_f2_held(packet,REC);
    const int press=z72_f2_pressed(packet,REC);
    if (!claimed_key) {
        if (!press || !enabled()) return;
        if (WORD(0xb25519b8u)!=1u || BYTE(0xb1811788u) ||
            BYTE(0xb181176cu) || WORD(0xb202f728u)!=0xb1821b1cu ||
            (BYTE(0xb1824f0cu)>=1u && BYTE(0xb1824f0cu)<=3u) ||
            (BYTE(0xb1828174u)>=1u && BYTE(0xb1828174u)<=3u)) return;
        const u32 state=load(&session);
        if (state==OPENING || state==RUNNING) stop_stream(USER);
        else if (state==OFF && load(&stage)==WARM && load(&range_active) && bound() &&
                 !encoder_pending && !WORD(0xb26b38c8u)) {
            publish(&failed,0);
            publish(&stop_reason,0);
            publish(&session,OPENING);
        }
    }
    claimed_key=down;
    z72_f2_clear_key((u32 *)packet,REC);
}

static u32 value(void)
{
    if (!enabled()) return Z72_VALUE_OFF;
    const u32 curve=load(&lut_override);
    return icon_base+12u+(curve<=3u ? curve : 0u);
}

static u32 option_status(u32 field)
{
    if (field==LOG_MODE) return value();
    const u32 split=load(&split_choice);
    if (!split) return Z72_VALUE_OFF;
    if (split<3u) return z72_value_digit(2u<<split);
    if (split==3u) return Z72_VALUE_16;
    const u32 image=z72_value_picture_id(Z72_PICTURE_32);
    return image ? image : Z72_VALUE_NONE;
}
static const struct z72_movie_options options={fields,2,selection,option_status,save_choice};

static u32 open_choice(u32 a,u32 b,u32 c,u32 d)
{
    (void)a; (void)b; (void)c; (void)d;
    return z72_movie_options_open(&options);
}

static void bind_icons(u32 label,u32 icon) { (void)label; icon_base=icon; }

static u32 icon(void)
{
    if (!enabled()) return 0;
    const u32 curve=load(&lut_override);
    const u32 base=icon_base+3u*(curve<=3u ? curve : 0u);
    const u32 state=load(&session);
    if (recording_live()) return base+1u;
    if (state!=OFF || load(&failed) || (load(&range_active) && load(&stage)!=WARM))
        return base+2u;
    return load(&range_active) && load(&stage)==WARM && bound() ? base : 0;
}

static const struct z72_icon_resource images[]={
    {0,sizeof(nlg_white),{0,0},nlg_white},
    {0,sizeof(nlg_red),{0,0},nlg_red},
    {0,sizeof(nlg_amber),{0,0},nlg_amber},
    {0,sizeof(b3g0_white),{0,0},b3g0_white},
    {0,sizeof(b3g0_red),{0,0},b3g0_red},
    {0,sizeof(b3g0_amber),{0,0},b3g0_amber},
    {0,sizeof(slg_white),{0,0},slg_white},
    {0,sizeof(slg_red),{0,0},slg_red},
    {0,sizeof(slg_amber),{0,0},slg_amber},
    {0,sizeof(flg_white),{0,0},flg_white},
    {0,sizeof(flg_red),{0,0},flg_red},
    {0,sizeof(flg_amber),{0,0},flg_amber},
    {0x100,sizeof(tone_val_nlog),{0,0},tone_val_nlog},
    {0x100,sizeof(tone_val_3g10),{0,0},tone_val_3g10},
    {0x100,sizeof(tone_val_slog),{0,0},tone_val_slog},
    {0x100,sizeof(tone_val_flog),{0,0},tone_val_flog}
};
static const struct z72_menu_resources resources={.icons=16,.images=images,.bind=bind_icons};
static const struct z72_feature_setup menu={
    .group=Z72_MOVIE_GROUP,.label_count=LABEL_COUNT,.label=menu_label,
    .open=open_choice,.value=value,.options=&options,
};
static void collect(struct z72_diagnostic_log *log)
{
    z72_diagnostics_u32(log,"enabled",enabled());
    z72_diagnostics_u32(log,"enable_err",load(&enable_err));
    z72_diagnostics_u32(log,"deferred_enable",load(&deferred_enable));
    z72_diagnostics_u32(log,"lut_override",load(&lut_override));
    z72_diagnostics_u32(log,"table_match",load(&table_match));
    z72_diagnostics_u32(log,"fps",active_fps());
    z72_diagnostics_u32(log,"dx_crop",load(&dx_crop));
    z72_diagnostics_u32(log,"src_w",source_size&0xffffu);
    z72_diagnostics_u32(log,"src_h",source_size>>16);
    z72_diagnostics_u32(log,"task",layout->task);
    z72_diagnostics_u32(log,"raw_4d4",load(&raw_4d4));
    z72_diagnostics_u32(log,"raw_4d6",load(&raw_4d6));
    z72_diagnostics_u32(log,"raw_2795",load(&raw_2795));
    z72_diagnostics_u32(log,"fail_stop",fail_snap.stop);
    z72_diagnostics_u32(log,"fail_sub",fail_snap.sub);
    z72_diagnostics_u32(log,"fail_y",fail_snap.y);
    z72_diagnostics_u32(log,"fail_pend_y",fail_snap.pend_y);
    z72_diagnostics_u32(log,"dup_slot_skips",load(&dup_slot_skips));
    z72_diagnostics_u32(log,"cadence",load(&last_cadence));
    z72_diagnostics_u32(log,"evf_lock",load(&evf_lock_ready));
    z72_diagnostics_u32(log,"fail_cadence",fail_snap.cadence);
    z72_diagnostics_u32(log,"fail_stage",fail_snap.stage);
    z72_diagnostics_u32(log,"fail_seen",fail_snap.seen);
    z72_diagnostics_u32(log,"fail_task",fail_snap.task);
    z72_diagnostics_u32(log,"fail_rate",fail_snap.rate);
    z72_diagnostics_u32(log,"fail_dx",fail_snap.dx);
    z72_diagnostics_u32(log,"fail_4d4",fail_snap.r4d4);
    z72_diagnostics_u32(log,"fail_2795",fail_snap.r2795);
    z72_diagnostics_u32(log,"fail_src_w",fail_snap.src_w);
    z72_diagnostics_u32(log,"fail_src_h",fail_snap.src_h);
    z72_diagnostics_u32(log,"session",load(&session));
    z72_diagnostics_u32(log,"stop",load(&stop_reason));
    z72_diagnostics_u32(log,"frames",load(&consumed));
    z72_diagnostics_u32(log,"io_error",clip.io_error);
}

static const struct z72_diagnostics_source diagnostics={"movie_log3g10",collect};

__attribute__((visibility("hidden"))) const struct z72_feature z72_movie_log3g10={
    .setup=&menu,.load_settings=load_choice,.after_live_idle=try_deferred_enable,
    .observe_raw_input=input,.owns_movie_capture=enabled,
    .movie_status_icon=icon,.resources=&resources,.diagnostics=&diagnostics,
};
