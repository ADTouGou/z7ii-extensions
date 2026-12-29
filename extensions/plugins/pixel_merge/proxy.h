/* SPDX-License-Identifier: MIT */
#ifndef Z72_PIXEL_MERGE_PROXY_H
#define Z72_PIXEL_MERGE_PROXY_H

#include "z72.h"

/* The playback copy of a committed merge: an ordinary small JPEG in DCIM on the same card,
 * with MERGED drawn in its pixels. */

/* The last committed output file (output.c). Valid until the next merge starts. */
struct merge_picture {
    char path[27];
    unsigned format,width,height;
    unsigned data;                  /* file offset of the first pixel; unused for JPEG */
    unsigned black[3],gain[3],orientation;
};
/* 0 when the last merge committed no file. */
const struct merge_picture *merge_picture_last(void);
/* Camera RGB in 14 bits per channel, green doubled, to sRGB in 16 bits, in place. The same
 * colour maths as the JPEG output. */
void merge_picture_render(unsigned short *samples,unsigned pixels);
/* Exif of the proxy: capture data of the first frame, IFD1 thumbnail at offset 1024.
 * stamp: the camera clock, 12-byte native layout. */
void merge_picture_exif(unsigned char header[1024],unsigned width,unsigned height,
                        const unsigned char stamp[12],unsigned thumbnail_bytes);

/* Merge worker only, after a successful merge. Saves the proxy and links it to the big
 * file. A failure leaves the merge as it is and no link. */
void merge_proxy_save(int (*stop_requested)(void));

struct z72_diagnostic_log;
void merge_proxy_log(struct z72_diagnostic_log *log);

#endif
