/* SPDX-License-Identifier: MIT */
#ifndef Z72_MERGE_LINK_H
#define Z72_MERGE_LINK_H

/* Links from the DCIM copy of a merged picture to the merged file in
 * Synthesis. Deleting the copy with a stock delete deletes the linked file.
 * Any doubt or mismatch keeps the file. */
#include "z72.h"

struct z72_diagnostic_log;

enum { MERGE_LINK_PATH_SIZE=sizeof("B:\\Synthesis\\PS000000.NEFX") };

/* path: "X:\Synthesis\PSnnnnnn.EXT". hash: size and fixed 64 KiB blocks. */
struct merge_big_file { char path[MERGE_LINK_PATH_SIZE]; unsigned size,high,hash; };

/* Purge and persist every link naming this path. Call once the final name is
 * chosen, before the commit rename. Returns 0 if the index was not written. */
int merge_link_forget(const char *path);
/* Reads the card: worker tasks only. Returns 1 and fills file, or 0. */
int merge_big_file_identify(const char *path,struct merge_big_file *file);
/* Link the published copy to file and persist. 0: no link was made. */
int merge_link_add(z72_u32 proxy_id,const struct merge_big_file *file);
/* A linked delete is running. A merge waits for it before writing. */
int merge_link_busy(void);
void merge_link_collect(struct z72_diagnostic_log *log);

#endif
