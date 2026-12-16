/* SPDX-License-Identifier: MIT */
#ifndef Z72_LUT_PEER_H
#define Z72_LUT_PEER_H

#include <stdint.h>
enum {
    FULL_EDGE=256, COLUMN_WORDS=16, DIRECTORY_WORDS=65536*COLUMN_WORDS,
    Y_PATTERNS=4096, C_PATTERNS=16384,
    FULL_BYTES=DIRECTORY_WORDS*4+(Y_PATTERNS+2*C_PATTERNS)*32,
    FULL_NODES=FULL_BYTES/4, CACHE_LOW=112, CACHE_EDGE=32
};

enum { LUT_PEER_PROTOCOL=0x4c32375au, LUT_PEER_VERSION=17, LUT_TABLE_BYTES=FULL_BYTES,
       LUT_ENTRIES=FULL_NODES, FULL_ROWS=16, FULL_WIDTH=8256 };
/* Both nonzero states keep the master from replacing the table. */
enum { LUT_IDLE, LUT_CHECKING, LUT_GRADING };
enum lut_jpeg_gate {
    LUT_JPEG_UNSEEN, LUT_JPEG_CONTEXT, LUT_JPEG_OUTPUT, LUT_JPEG_ALREADY_SUBMITTED,
    LUT_JPEG_MODE, LUT_JPEG_SURFACE, LUT_JPEG_GRADED
};

struct lut_lane {
    _Alignas(64) struct { uint32_t serial,width; } job;
    _Alignas(64) uint32_t completed;
    _Alignas(64) unsigned char tile[2*FULL_ROWS*FULL_WIDTH];
};

struct lut_worker_state { _Alignas(64) uint32_t value; };

struct lut_peer {
    /* The main E6 writes the header and table, only while consumers are idle. */
    _Alignas(64) struct {
        uint32_t enabled;
        uint32_t workers,generation;
    } control;
    _Alignas(64) uint32_t ready;
    _Alignas(64) uint32_t busy;
    struct lut_worker_state helper[2];
    struct lut_lane lanes[2];
    _Alignas(64) uint32_t table[LUT_ENTRIES];
};

extern struct lut_peer z72_jpeg_mailbox;
void z72_jpeg_start(void);

#endif
