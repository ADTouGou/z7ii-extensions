/* SPDX-License-Identifier: MIT */
/* Standard camera merge. Compare the packed shortcut with separate Bayer
 * accumulations and the grouped lens correction with scalar interpolation. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nef_file.h"
#include "../../../extensions/plugins/pixel_merge/pixel_merge.h"

#include "work_buffer.h"
int z72_buffer_acquire(struct z72_buffer *b, z72_u32 bytes, z72_u32 flags)
{
    if (flags != Z72_LOCAL_ONLY || b->data) return 0;
    b->data = malloc(bytes);
    return b->data != NULL;
}
void __aeabi_memcpy4(void *dst, const void *src, z72_u32 size) { memcpy(dst, src, size); }
static unsigned char nx_scan[NX_SCAN_BYTES];
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#include "../../../extensions/plugins/pixel_merge/pixels.h"
#include "../../../extensions/plugins/pixel_merge/motion.h"
#include "../../../extensions/plugins/pixel_merge/lens_correction.h"
#pragma GCC diagnostic pop

#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr, "test_camera_bands:%d: %s\n", __LINE__, #expr); exit(1); \
} } while (0)

enum { PITCH = MERGE_ROWS * MERGE_ROW_BYTES, BAND = 4 * MERGE_ROWS * MERGE_WIDTH * 3 };
static _Alignas(64) unsigned char packed[32 * PITCH];
static unsigned short raw[MERGE_RAW_WIDTH * MERGE_ROWS], expected[BAND], got[BAND];
static unsigned short first[MERGE_RAW_WIDTH * MERGE_ROWS];
static struct merge_motion_sums separate[2], grouped;

static void fill(unsigned char *data, size_t bytes)
{
    unsigned v = 41;
    for (size_t i = 0; i < bytes; ++i) {
        v = v * 1664525u + 1013904223u;
        data[i] = (unsigned char)(v >> 24);
    }
}

static void check_unpack(void)
{
    for (unsigned offset = 0; offset < 4; ++offset) {
        nx_unpack_packed_rows(raw, packed + offset, MERGE_ROWS);
        for (unsigned y = 0; y < MERGE_ROWS; ++y) {
            const unsigned char *row = packed + offset + y * MERGE_ROW_BYTES;
            for (unsigned x = 0; x < MERGE_RAW_WIDTH; ++x) {
                unsigned sample = 0;
                for (unsigned i = 0; i < 14; ++i) {
                    unsigned bit = 14*x + i;
                    sample |= ((row[bit/8] >> (bit%8)) & 1u) << i;
                }
                CHECK(raw[y * MERGE_RAW_WIDTH + x] == sample);
            }
        }
    }
}

static void check_merge(unsigned frames)
{
    unsigned scale = frames >= 16 ? 2 : 1;
    memset(expected, 0, sizeof(expected));
    memset(got, 0xff, sizeof(got));  /* every channel must be initialised */
    memset(separate, 0, sizeof(separate));
    memset(&grouped, 0, sizeof(grouped));
    for (unsigned n = 0; n < frames; ++n) {
        struct merge_alignment a = merge_nominal(n, scale);
        nx_unpack_packed_rows(raw, packed + n * PITCH, MERGE_ROWS);
        /* In two halves, as when both processors share a strip. */
        if (merge_motion_second(n)) {
            int later = merge_motion_cycle(n, scale);
            const unsigned half = MERGE_PEER_HALF_ROWS;
            merge_motion_frame(&separate[0], expected, raw, &a, scale, 0, half, later);
            merge_motion_frame(&separate[1], expected + half*scale*MERGE_WIDTH*scale*3,
                               raw + half*MERGE_RAW_WIDTH, &a, scale, half, half, later);
        }
        merge_accumulate_rows(expected, raw, &a, scale, MERGE_ROWS);
        if (n & 3) continue;
        for (unsigned y = 0; y < MERGE_ROWS; ++y) {
            const unsigned char *p = packed + n * PITCH + y * MERGE_ROW_BYTES;
            unsigned short *out = got + ((y * scale + a.suby) * MERGE_WIDTH * scale + a.subx) * 3;
            merge_quad_row(out, p, p + PITCH, p + 2 * PITCH, p + 3 * PITCH, scale,
                           (y + a.suby) & 1, n >= 4 * scale * scale, &grouped, y);
        }
    }
    CHECK(!memcmp(expected, got, MERGE_WIDTH * MERGE_ROWS * scale * scale * 6));
    for (size_t i = 0; i < sizeof(grouped)/4; ++i)
        CHECK(((unsigned *)&grouped)[i] == ((unsigned *)&separate[0])[i] + ((unsigned *)&separate[1])[i]);
}

static unsigned sample(const struct merge_ca *s, unsigned x, unsigned y, unsigned c, int factor)
{
    int dx = (int)(16*x) - s->center_x, dy = (int)(16*y) - s->center_y;
    unsigned u = merge_ca_coordinate(x*256, dx, factor, (s->width-1)*256);
    unsigned v = merge_ca_coordinate(y*256, dy, factor, (s->height-1)*256);
    const unsigned short *top = merge_ca_source(s, v>>8);
    const unsigned short *bottom = merge_ca_source(s, (v+255)>>8);
    unsigned l = 3*(u>>8)+c, r = 3*((u+255)>>8)+c, wx = u&255, wy = v&255;
    unsigned a = (256-wx)*top[l] + wx*top[r];
    unsigned b = (256-wx)*bottom[l] + wx*bottom[r];
    return ((256-wy)*a + wy*b + 32768u) >> 16;
}

static void check_lens(const struct merge_ca_profile *p, unsigned scale)
{
    struct merge_ca s;
    struct z72_buffer owner = {0};
    CHECK(merge_ca_init(&s, p, (struct merge_offset){2, -1}, scale, &owner) == MERGE_CA_APPLIED);
    fill((unsigned char *)s.rows, s.capacity * s.stride * sizeof(*s.rows));
    unsigned lines[] = {0, 1, s.margin, 1501, s.height/2, s.height-2, s.height-1};
    for (size_t i = 0; i < sizeof(lines)/sizeof(*lines); ++i) {
        unsigned y = lines[i], end = y + s.margin + 1;
        s.input_rows = end < s.height ? end : s.height;
        s.head = s.input_rows % s.capacity;
        s.output_rows = y;
        merge_ca_row(&s, y, got);
        for (unsigned x = 0; x < s.width; ++x) {
            unsigned radius = s.radius_x[x] + merge_ca_radius((int)(16*y)-s.center_y, scale);
            if (radius >= MERGE_CA_RADIUS_SIZE) radius = MERGE_CA_RADIUS_SIZE - 1;
            CHECK(got[3*x+1] == merge_ca_source(&s, y)[3*x+1]);
            for (unsigned c = 0; c < 2; ++c) {
                int factor = merge_ca_factor(p->coefficients[c], radius);
                CHECK(got[3*x+2*c] == sample(&s, x, y, 2*c, factor));
            }
        }
    }
    free(owner.data);
}

/* A scene as the frames see it: position in output pixels, value above black. */
enum { STILL, CLOUD, BRANCH, EXTREME };
static unsigned scene(unsigned kind, unsigned frame, int x, int y, unsigned c, unsigned *seed)
{
    *seed = *seed*1664525u + 1013904223u;
    if (kind == EXTREME) return *seed >> 31 ? 16383 : 0;
    unsigned v = 3000 + 200*c + (*seed >> 27);
    /* Fine coloured lines with the period of the grid, and a hard edge. */
    if (kind == STILL) return v + ((x & 3) == (int)c)*900 + (((y & 3) == 1) + (x/40 & 1))*1500;
    if (kind == CLOUD) return v + (frame*7 & 15)*40;
    return v + ((unsigned)(x + 3*(int)frame)/24 & 1)*2500;
}

static void strip(unsigned kind, unsigned frames, unsigned top, struct merge_motion_sums *sums)
{
    static unsigned seed = 5;
    unsigned scale = frames >= 16 ? 2 : 1;
    memset(got, 0, sizeof(got));
    memset(sums, 0, 2*sizeof(*sums));
    for (unsigned n = 0; n < frames; ++n) {
        struct merge_alignment a = merge_nominal(n, scale);
        for (unsigned y = 0; y < MERGE_ROWS; ++y)
            for (unsigned x = 0; x < MERGE_RAW_WIDTH; ++x) {
                unsigned c = ((y + (unsigned)a.y) & 1) + (x & 1);
                int u = (int)scale*((int)x - MERGE_LEFT - a.x) + (int)a.subx;
                int v = (int)(scale*(top + y) + a.suby);
                raw[y*MERGE_RAW_WIDTH + x] = (unsigned short)(kind == EXTREME ? 0 : 1008);
                raw[y*MERGE_RAW_WIDTH + x] += (unsigned short)scene(kind, n, u, v, c, &seed);
            }
        if (!n) memcpy(first, raw, sizeof(first));
        if (merge_motion_second(n))
            merge_motion_frame(&sums[n & 1], got, raw, &a, scale, 0, MERGE_ROWS, merge_motion_cycle(n, scale));
        merge_accumulate_rows(got, raw, &a, scale, MERGE_ROWS);
    }
}

/* The moving scenes are the same in every row, so that only the grid differs between rows.
 * In thousandths of the largest sample. */
static unsigned grid(const unsigned short *p, unsigned width, unsigned rows)
{
    unsigned long long sum = 0, stride = 3*width;
    unsigned high = 1;
    for (size_t i = 0; i < (rows - 1)*stride; ++i) {
        sum += (unsigned)abs(p[i + stride] - p[i]);
        if (p[i] > high) high = p[i];
    }
    return (unsigned)(sum*1000/((rows - 1)*stride*high));
}

static void check_motion(unsigned kind, unsigned frames)
{
    enum { STRIPS = 5 };
    unsigned scale = frames >= 16 ? 2 : 1, repeated = frames == 8 || frames == 32;
    unsigned width = MERGE_WIDTH*scale, stride = 3*width, high = MERGE_ROWS*scale;
    size_t line = stride*sizeof(*got);
    unsigned short *in = malloc(STRIPS*high*line), *out = malloc(STRIPS*high*line), *to[MERGE_MOTION_ROWS];
    struct merge_motion *m = aligned_alloc(64, (merge_motion_size(scale, high) + 63u) & ~63u);
    struct merge_motion *n = aligned_alloc(64, (merge_motion_size(scale, 0) + 63u) & ~63u);
    CHECK(in && out && m && n);
    merge_motion_start(m, scale, repeated, 1008, 100);
    merge_motion_start(n, scale, repeated, 1008, 100);
    unsigned rows = 0, blocks = merge_motion_blocks(n);
    for (unsigned s = 0; rows < STRIPS*high; ++s) {
        int drain = s >= STRIPS;
        CHECK(s < STRIPS + 2);
        if (!drain) {
            strip(kind, frames, s*MERGE_ROWS, m->lane);
            memcpy(n->lane, m->lane, sizeof(m->lane));
            memcpy(merge_motion_reference(m), first, sizeof(first));
            memcpy(merge_motion_reference(n), first, sizeof(first));
            memcpy(in + s*high*stride, got, high*line);
            for (unsigned b = blocks; b--;) merge_motion_weigh(n, got, b);
        }
        /* The other processor writes elsewhere, in any order and with two cores. */
        merge_motion_join(n, drain);
        unsigned done = merge_motion_count(n);
        CHECK(done <= high && rows + done <= STRIPS*high);
        for (unsigned i = 0; i < done; ++i) to[i] = out + (rows + i)*stride;
        for (unsigned b = 0; b < blocks; b += 6)
            merge_motion_apply(n, got, blocks - b - 6, blocks - b, b/6 & 1, to);
        if (!drain) for (unsigned i = 0; i < merge_motion_kept_rows(scale); ++i) merge_motion_keep(n, got, i);
        merge_motion_next(n);
        CHECK(merge_motion_band(m, got, drain ? 0 : high) == done);
        CHECK(!memcmp(merge_motion_result(m), out + rows*stride, done*line));
        rows += done;
    }
    CHECK(!merge_motion_band(m, got, 0));
    if (kind == STILL) CHECK(!memcmp(in, out, rows*line));
    if (kind == CLOUD || kind == BRANCH) {
        unsigned before = grid(in, width, rows), after = grid(out, width, rows);
        CHECK(before >= 15 && after*7 <= before);
    }
    for (size_t i = 0; i < (size_t)rows*stride; ++i)
        CHECK(out[i] <= (kind == EXTREME ? 16383u : 17391u) << (repeated + (i%3 == 1)));
    free(in); free(out); free(m); free(n);
}

/* Only the lens with measured coefficients replaces what the NEF reports. */
static void check_measured(const struct merge_ca_profile *reported)
{
    static ps_lens_entry viltrox35, other;
    viltrox35.lens_id = 2820;
    struct merge_ca_profile profile = *reported;
    merge_ca_measured(&profile, 0);
    merge_ca_measured(&profile, &other);
    CHECK(!memcmp(&profile, reported, sizeof(profile)));
    merge_ca_measured(&profile, &viltrox35);
    CHECK(profile.present && memcmp(&profile, reported, sizeof(profile)));
    for (unsigned scale = 1; scale <= 2; ++scale) check_lens(&profile, scale);
    profile.present = 0;
    merge_ca_measured(&profile, &viltrox35);
    CHECK(profile.present);
}

int main(void)
{
    const struct merge_ca_profile profiles[] = {
        {{{65, -16, -3}, {-125, 188, -80}}, 1},
        {{{0, 0, 0}, {-256, 0, 0}}, 1},
        {{{100, -5000, 1200}, {2300, -16000, 16000}}, 1}
    };
    fill(packed, sizeof(packed));
    check_unpack();
    for (unsigned n = 4; n <= 32; n *= 2) check_merge(n);
    /* Exercise carry and saturation boundaries in both repeated cycles. */
    memset(packed, 255, sizeof(packed));
    for (unsigned n = 4; n <= 32; n *= 2) check_merge(n);
    memset(packed, 0, sizeof(packed));
    check_merge(32);
    for (unsigned scale = 1; scale <= 2; ++scale)
        for (size_t i = 0; i < sizeof(profiles)/sizeof(*profiles); ++i)
            check_lens(&profiles[i], scale);
    check_measured(&profiles[0]);
    for (unsigned kind = STILL; kind <= EXTREME; ++kind)
        for (unsigned n = 4; n <= 32; n *= 2) check_motion(kind, n);
    return 0;
}
