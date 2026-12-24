/* SPDX-License-Identifier: MIT */
/* Unified zero-routing Gen2-r6 Pet AF cascade inside the single pet_af slave plugin:
 *   Stage 1: body_v3_kd   ( 8,036 params) -> full 384x256 frame -> top body ROI (+8% margin)
 *   Stage 2: head_v3_kd   ( 8,036 params) -> zoomed 384x256 ROI -> head box (~30ms total budget)
 *   Stage 3: eye_w36b8_sh (14,402 params) -> 32x32 head crop   -> subpixel eyes (gated >= -720)
 *
 * Zero float, zero libm, zero changes to shared bird_cascade_infer.h or Z72APP.BIN ABI.
 */
#include "subject_af_types.h"
#define Z72_AF_FULL_FRAME
#include "../bird_af/bird_fixed_infer.h"
#include "body_v3_kd_weights.h"
#include "head_v3_kd_weights.h"
#include "eye_w36b8_weights.h"
#include "pet_af_cascade_v2.h"

enum {
    PET_BODY_DISPLAY_GATE_Q9 = -760, /* r6: r2 sweet spot (-760) for AF-C speed & recall */
    PET_HEAD_DISPLAY_Q9      = -840, /* r6: balanced head gate for higher confirmation rate */
    PET_EYE_STAGE_GATE_Q9    = -720, /* r6: keep r5 Stage 3 gate to cut peak latency spikes */
    PET_EYE_LOCK_TEST_Q9     =  200, /* Relaxed for real Z7II eye-lock observation */
    PET_EYE_CH               = 36,
    PET_EYE_BLOCKS           = 8,
    PET_EYE_SIZE             = 32,
};

struct z72_pet_af_telemetry {
    uint32_t calls;
    uint32_t body_pass;
    uint32_t head_pass;
    uint32_t eye_lock;
    int32_t  last_body_q9;
    int32_t  last_head_q9;
    int32_t  last_eye_l_q9;
    int32_t  last_eye_r_q9;
    uint16_t last_cx, last_cy, last_w, last_h;
    uint8_t  last_geom_ok;
    uint8_t  last_state;
    uint8_t  reserved[2];
};

__attribute__((used, visibility("hidden")))
struct z72_pet_af_telemetry z72_pet_af_log;

/* Static workspaces (reused safely per frame inside the single slave worker) */
static _Alignas(4) unsigned char pet_roi_frame[BIRD_FRAME_W * BIRD_FRAME_H];
static _Alignas(4) unsigned char pet_eye_crop[PET_EYE_SIZE * PET_EYE_SIZE];

/* eye_w36b8_shared buffers */
static _Alignas(4) int16_t pet_eye_buf0[PET_EYE_GRID * PET_EYE_GRID * PET_EYE_CH];
static _Alignas(4) int16_t pet_eye_buf1[PET_EYE_GRID * PET_EYE_GRID * PET_EYE_CH];

static int bird_fixed_parallel(const int16_t *src, int16_t *dst, unsigned width, unsigned height,
                               const struct bird_fixed_layer *layer, int relu)
{
    (void)src; (void)dst; (void)width; (void)height; (void)layer; (void)relu;
    return 0;
}

static unsigned pet_offset(int logit)
{
    static const int16_t thresholds[] = {-1386, -750, -403, -128, 129, 404, 751, 1387};
    unsigned pixel = 0;
    while (pixel < 8u && logit >= thresholds[pixel]) ++pixel;
    return pixel;
}

static void pet_crop_resize_roi(const unsigned char *src, unsigned rx0, unsigned ry0,
                                unsigned rx1, unsigned ry1, unsigned char *dst)
{
    unsigned rw = rx1 > rx0 ? rx1 - rx0 : 1u;
    unsigned rh = ry1 > ry0 ? ry1 - ry0 : 1u;
    for (unsigned y = 0; y < BIRD_FRAME_H; ++y) {
        unsigned sy = ry0 + (y * rh) / BIRD_FRAME_H;
        if (sy >= BIRD_FRAME_H) sy = BIRD_FRAME_H - 1u;
        const unsigned char *srow = src + sy * BIRD_FRAME_W;
        unsigned char *drow = dst + y * BIRD_FRAME_W;
        for (unsigned x = 0; x < BIRD_FRAME_W; ++x) {
            unsigned sx = rx0 + (x * rw) / BIRD_FRAME_W;
            if (sx >= BIRD_FRAME_W) sx = BIRD_FRAME_W - 1u;
            drow[x] = srow[sx];
        }
    }
}

static void pet_axis(int center, int side, int extent, int out[PET_EYE_SIZE])
{
    int left = center - side / 2;
    if (left < 0) left = 0;
    if (left > extent - side) left = extent - side;
    for (int i = 0; i < PET_EYE_SIZE; ++i)
        out[i] = left + (((2 * i + 1) * side) >> 6);
}

static void pet_eye_forward(const unsigned char *pixels, int16_t out[2 * PET_EYE_GRID * PET_EYE_GRID])
{
    for (unsigned y = 0; y < PET_EYE_GRID; ++y) for (unsigned x = 0; x < PET_EYE_GRID; ++x) {
        int16_t *v = pet_eye_buf0 + (y * PET_EYE_GRID + x) * 4;
        const unsigned char *p = pixels + (2 * y) * PET_EYE_SIZE + 2 * x;
        v[0] = (int)p[0] * 4 - 512;
        v[1] = (int)p[1] * 4 - 512;
        v[2] = (int)p[PET_EYE_SIZE] * 4 - 512;
        v[3] = (int)p[PET_EYE_SIZE + 1] * 4 - 512;
    }
    bird_fixed_conv(pet_eye_buf0, pet_eye_buf1, PET_EYE_GRID, PET_EYE_GRID, pet_eye_layers, 1);
    for (unsigned layer = 1; layer < 1 + 2 * PET_EYE_BLOCKS; layer += 2) {
        bird_fixed_conv(pet_eye_buf1, pet_eye_buf0, PET_EYE_GRID, PET_EYE_GRID, pet_eye_layers + layer, 1);
        bird_fixed_conv(pet_eye_buf0, pet_eye_buf1, PET_EYE_GRID, PET_EYE_GRID, pet_eye_layers + layer + 1, 1);
    }
    bird_fixed_conv(pet_eye_buf1, bird_cascade_output, PET_EYE_GRID, PET_EYE_GRID,
                    pet_eye_layers + 1 + 2 * PET_EYE_BLOCKS, 0);
    for (unsigned i = 0; i < 2 * PET_EYE_GRID * PET_EYE_GRID; ++i)
        out[i] = bird_cascade_output[i];
}

int z72_pet_af_infer(const unsigned char *image, const struct z72_subject_af_roi *roi,
                     struct z72_subject_af_hit *hit)
{
    __atomic_add_fetch(&z72_pet_af_log.calls, 1u, __ATOMIC_RELAXED);

    /* Stage 1: body_v3_kd on full 384x256 frame */
    bird_cascade_input(image, 0, 0, 1, BIRD_BODY_W, BIRD_BODY_H, 8);
    bird_cascade_forward(BIRD_BODY_W, BIRD_BODY_H, pet_body_layers);
    int body_best = -32768;
    unsigned bx = BIRD_FRAME_W / 2u, by = BIRD_FRAME_H / 2u, bw = BIRD_FRAME_W, bh = BIRD_FRAME_H;
    for (unsigned y = 0; y < BIRD_BODY_H; ++y) for (unsigned x = 0; x < BIRD_BODY_W; ++x) {
        const int16_t *v = bird_cascade_output + 8 * (y * BIRD_BODY_W + x);
        if (v[0] <= body_best) continue;
        unsigned px = bird_fixed_clamp(8 * x + pet_offset(v[1]), 0, BIRD_FRAME_W - 1);
        unsigned py = bird_fixed_clamp(8 * y + pet_offset(v[2]), 0, BIRD_FRAME_H - 1);
        if (!z72_subject_af_contains(roi, px, py)) continue;
        body_best = v[0];
        bx = px; by = py;
        bw = bird_cascade_extent(v[3]);
        bh = bird_cascade_extent(v[4]);
    }
    z72_pet_af_log.last_body_q9 = body_best;

    unsigned rx0 = 0, ry0 = 0, rx1 = BIRD_FRAME_W, ry1 = BIRD_FRAME_H;
    if (body_best >= PET_BODY_DISPLAY_GATE_Q9 && bw >= 16u && bh >= 16u) {
        __atomic_add_fetch(&z72_pet_af_log.body_pass, 1u, __ATOMIC_RELAXED);
        int x0 = (int)bx - (int)(bw / 2u);
        int y0 = (int)by - (int)(bh / 2u);
        int mx = (int)(bw * 8u / 100u);
        int my = (int)(bh * 8u / 100u);
        rx0 = (unsigned)bird_fixed_clamp(x0 - mx, 0, BIRD_FRAME_W - 2);
        ry0 = (unsigned)bird_fixed_clamp(y0 - my, 0, BIRD_FRAME_H - 2);
        rx1 = (unsigned)bird_fixed_clamp(x0 + (int)bw + mx, (int)rx0 + 2, BIRD_FRAME_W);
        ry1 = (unsigned)bird_fixed_clamp(y0 + (int)bh + my, (int)ry0 + 2, BIRD_FRAME_H);
    }

    /* Stage 2: head_v3_kd (8,036 params) on zoomed 384x256 ROI */
    const unsigned char *head_src = image;
    if (rx0 > 0 || ry0 > 0 || rx1 < BIRD_FRAME_W || ry1 < BIRD_FRAME_H) {
        pet_crop_resize_roi(image, rx0, ry0, rx1, ry1, pet_roi_frame);
        head_src = pet_roi_frame;
    }
    bird_cascade_input(head_src, 0, 0, 1, BIRD_BODY_W, BIRD_BODY_H, 8);
    bird_cascade_forward(BIRD_BODY_W, BIRD_BODY_H, pet_head_layers);

    int head_best = PET_HEAD_DISPLAY_Q9 - 1;
    unsigned hx = 0, hy = 0, hw = 0, hh = 0;
    unsigned rw = rx1 - rx0, rh = ry1 - ry0;
    for (unsigned y = 0; y < BIRD_BODY_H; ++y) for (unsigned x = 0; x < BIRD_BODY_W; ++x) {
        const int16_t *v = bird_cascade_output + 8 * (y * BIRD_BODY_W + x);
        if (v[0] <= head_best) continue;
        unsigned lx = bird_fixed_clamp(8 * x + pet_offset(v[1]), 0, BIRD_FRAME_W - 1);
        unsigned ly = bird_fixed_clamp(8 * y + pet_offset(v[2]), 0, BIRD_FRAME_H - 1);
        unsigned fx = rx0 + (lx * rw) / BIRD_FRAME_W;
        unsigned fy = ry0 + (ly * rh) / BIRD_FRAME_H;
        if (!z72_subject_af_contains(roi, fx, fy)) continue;
        head_best = v[0];
        hx = fx; hy = fy;
        hw = (bird_cascade_extent(v[3]) * rw) / BIRD_FRAME_W;
        hh = (bird_cascade_extent(v[4]) * rh) / BIRD_FRAME_H;
    }
    z72_pet_af_log.last_head_q9 = head_best;
    if (head_best < PET_HEAD_DISPLAY_Q9 || hw < 4u || hh < 4u || hw >= BIRD_FRAME_W || hh >= BIRD_FRAME_H) {
        z72_pet_af_log.last_state = 0;
        return 0;
    }
    __atomic_add_fetch(&z72_pet_af_log.head_pass, 1u, __ATOMIC_RELAXED);

    /* Stage 3: eye_w36b8_shared (zero-routing single model) on 32x32 head crop.
     * Gate on confident head_best so marginal head boxes don't trigger Stage 3 latency spikes.
     */
    unsigned out_x = hx, out_y = hy, out_w = hw, out_h = hh;
    uint8_t state = 1;
    if (head_best >= PET_EYE_STAGE_GATE_Q9) {
        int side = bird_fixed_clamp((int)(hw > hh ? hw : hh), 20, 240);
        int xs[PET_EYE_SIZE], ys[PET_EYE_SIZE];
        pet_axis((int)hx, side, BIRD_FRAME_W, xs);
        pet_axis((int)hy, side, BIRD_FRAME_H, ys);
        for (int r = 0; r < PET_EYE_SIZE; ++r) {
            const unsigned char *srow = image + ys[r] * BIRD_FRAME_W;
            for (int c = 0; c < PET_EYE_SIZE; ++c)
                pet_eye_crop[r * PET_EYE_SIZE + c] = srow[xs[c]];
        }
        int16_t eye_maps[2 * PET_EYE_GRID * PET_EYE_GRID];
        pet_eye_forward(pet_eye_crop, eye_maps);
        struct pet_eye_decode el = pet_eye_decode_subpixel(eye_maps);
        struct pet_eye_decode er = pet_eye_decode_subpixel(eye_maps + PET_EYE_GRID * PET_EYE_GRID);

        int32_t lx_px = xs[1] + ((el.cell_x_q8 * (xs[PET_EYE_SIZE - 1] - xs[1])) / (15 * 256));
        int32_t ly_px = ys[1] + ((el.cell_y_q8 * (ys[PET_EYE_SIZE - 1] - ys[1])) / (15 * 256));
        int32_t rx_px = xs[1] + ((er.cell_x_q8 * (xs[PET_EYE_SIZE - 1] - xs[1])) / (15 * 256));
        int32_t ry_px = ys[1] + ((er.cell_y_q8 * (ys[PET_EYE_SIZE - 1] - ys[1])) / (15 * 256));
        int geom_ok = pet_eye_geometry_ok(lx_px, ly_px, rx_px, ry_px, side);
        int32_t mean_eye_q9 = (el.peak_q9 + er.peak_q9) >> 1;

        z72_pet_af_log.last_eye_l_q9 = el.peak_q9;
        z72_pet_af_log.last_eye_r_q9 = er.peak_q9;
        z72_pet_af_log.last_geom_ok = (uint8_t)geom_ok;

        if (geom_ok && mean_eye_q9 >= PET_EYE_LOCK_TEST_Q9) {
            __atomic_add_fetch(&z72_pet_af_log.eye_lock, 1u, __ATOMIC_RELAXED);
            out_x = (unsigned)bird_fixed_clamp((lx_px + rx_px) >> 1, 0, BIRD_FRAME_W - 1);
            out_y = (unsigned)bird_fixed_clamp((ly_px + ry_px) >> 1, 0, BIRD_FRAME_H - 1);
            state = 2;
        }
    } else {
        z72_pet_af_log.last_eye_l_q9 = -32768;
        z72_pet_af_log.last_eye_r_q9 = -32768;
        z72_pet_af_log.last_geom_ok = 0;
    }
    z72_pet_af_log.last_cx = (uint16_t)out_x;
    z72_pet_af_log.last_cy = (uint16_t)out_y;
    z72_pet_af_log.last_w = (uint16_t)out_w;
    z72_pet_af_log.last_h = (uint16_t)out_h;
    z72_pet_af_log.last_state = state;

    *hit = (struct z72_subject_af_hit){
        z72_subject_af_fraction(out_x, BIRD_FRAME_W), z72_subject_af_fraction(out_y, BIRD_FRAME_H),
        z72_subject_af_fraction(out_w, BIRD_FRAME_W), z72_subject_af_fraction(out_h, BIRD_FRAME_H)
    };
    return 1;
}
