/* SPDX-License-Identifier: MIT */
#ifndef Z72_WORK_BUFFER_H
#define Z72_WORK_BUFFER_H
#include "z72.h"

/* Main CPU task context. Zero-initialize, keep the handle at a stable
 * address, and release after the last consumer. Contents are unspecified. */
enum z72_buffer_source {
    Z72_BUFFER_NONE, Z72_BUFFER_LOCAL, Z72_BUFFER_HEAP=3, Z72_BUFFER_GENERAL
};
struct z72_buffer {
    unsigned char *data;
    void *owner;
    enum z72_buffer_source source;
};

/* Prefer main private RAM. Native pools require explicit opt-in, for
 * example when a peripheral can only address shared RAM. */
enum {
    Z72_LOCAL_ONLY=0, Z72_ALLOW_NATIVE=2, Z72_NATIVE_ONLY=4
};
int z72_buffer_acquire(struct z72_buffer *buffer,z72_u32 bytes,z72_u32 flags);
void z72_buffer_release(struct z72_buffer *buffer);
#endif
