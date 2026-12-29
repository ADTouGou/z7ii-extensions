/* SPDX-License-Identifier: MIT */
#ifndef Z72_DCF_JPEG_H
#define Z72_DCF_JPEG_H

#include "z72.h"

/* One ordinary JPEG in DCIM, with a DCF thumbnail and MPF previews, registered through the
 * native photo file lifecycle. One save at a time; main CPU task context. */
enum { DCF_JPEG_HEADER=1024, DCF_JPEG_CHUNK=65536, DCF_JPEG_CONTEXT=0x2870,
       DCF_JPEG_THUMB_WIDTH=160, DCF_JPEG_THUMB_HEIGHT=120,
       DCF_JPEG_PREVIEW_WIDTH=1620, DCF_JPEG_PREVIEW_HEIGHT=1080 };
enum dcf_jpeg_stage { DCF_JPEG_NONE, DCF_JPEG_GUARD, DCF_JPEG_DATE, DCF_JPEG_WORKSPACE, DCF_JPEG_ENCODE,
    DCF_JPEG_RESERVE, DCF_JPEG_ID, DCF_JPEG_OBJECT, DCF_JPEG_DESTINATION, DCF_JPEG_OPEN, DCF_JPEG_WRITE,
    DCF_JPEG_FINALIZE, DCF_JPEG_METADATA, DCF_JPEG_READY };

/* notice: the native image notice of a saved file, when noticed is nonzero. The caller
 * publishes it after dcf_jpeg_save returns, to the catalogue only or also to observers. */
struct dcf_jpeg_state { z72_u32 stage,status,id,noticed,notice[5]; };
enum { DCF_JPEG_EVENT=0x041f0002u };

struct dcf_jpeg {
    const unsigned char *pixels;    /* R, G, B first in each pixel of `step` bytes */
    z72_u32 width,height,step;
    z72_u32 main_width,main_height;
    z72_u32 main_limit,preview_limit;       /* encoded bytes */
    char drive;
    /* opening: also check everything that must hold before a file is created. */
    int (*allowed)(const struct dcf_jpeg *job,int opening);
    /* Fills the DCF_JPEG_HEADER bytes of Exif. date: current clock, native 12-byte layout.
     * thumbnail_bytes is 0 while the previews are encoded. */
    void (*exif)(const struct dcf_jpeg *job,unsigned char *header,z72_u32 width,z72_u32 height,
                 const unsigned char date[12],z72_u32 thumbnail_bytes);
    /* Optional: draw over eight rows of RGB of any of the encoded images, from row y. */
    void (*mark)(const struct dcf_jpeg *job,unsigned char *rows,z72_u32 stride,z72_u32 y,
                 z72_u32 width,z72_u32 height);
    const void *(*stage)(const void *data,z72_u32 bytes);  /* DCF_JPEG_CHUNK card transfer copy */
    unsigned char *context;         /* DCF_JPEG_CONTEXT bytes */
    const void *arg;
    struct dcf_jpeg_state *state;
};

int dcf_jpeg_save(const struct dcf_jpeg *job);
/* photo_events.defer_image of every feature that saves through dcf_jpeg_save. */
int dcf_jpeg_defer_image(z72_u32 event,z72_u32 argument);

#endif
