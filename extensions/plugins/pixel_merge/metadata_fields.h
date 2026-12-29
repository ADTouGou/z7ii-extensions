/* SPDX-License-Identifier: MIT */
/* The capture fields every merged file carries: written by metadata.h, read back by
 * merged_file.c. */
#ifndef Z72_PIXEL_MERGE_METADATA_FIELDS_H
#define Z72_PIXEL_MERGE_METADATA_FIELDS_H

enum {
    META_MAKE,META_MODEL,META_EXPOSURE,META_APERTURE,META_PROGRAM,
    META_ISO,META_ISO_TYPE,META_ISO_SPEED,META_DATE,META_TIME_ZONE,
    META_COMPENSATION,META_FOCAL,META_SUBSECOND,META_EXPOSURE_MODE,
    META_WHITE_BALANCE,META_LENS_MAKE,META_LENS_MODEL,META_FIELDS
};

static const struct merge_metadata_tag {
    unsigned short tag;
    unsigned char type,size;
} merge_metadata_tags[META_FIELDS]={
    [META_MAKE]={0x010f,2,32}, [META_MODEL]={0x0110,2,32},
    [META_EXPOSURE]={0x829a,5,8}, [META_APERTURE]={0x829d,5,8},
    [META_PROGRAM]={0x8822,3,2}, [META_ISO]={0x8827,3,2},
    [META_ISO_TYPE]={0x8830,3,2}, [META_ISO_SPEED]={0x8833,4,4},
    [META_DATE]={0x9003,2,20}, [META_TIME_ZONE]={0x9011,2,7},
    [META_COMPENSATION]={0x9204,10,8}, [META_FOCAL]={0x920a,5,8},
    [META_SUBSECOND]={0x9291,2,16}, [META_EXPOSURE_MODE]={0xa402,3,2},
    [META_WHITE_BALANCE]={0xa403,3,2}, [META_LENS_MAKE]={0xa433,2,64},
    [META_LENS_MODEL]={0xa434,2,64}
};

struct merge_metadata_value { unsigned char size,data[64]; };
struct merge_metadata { struct merge_metadata_value fields[META_FIELDS]; unsigned count; };

#endif
