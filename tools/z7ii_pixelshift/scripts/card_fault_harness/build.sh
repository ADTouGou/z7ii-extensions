#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Build the card fault harnesses into WORKDIR (host only, nothing is sent to a camera):
#   WORKDIR/card_sim       pixel_merge output.c + advanced.h with the card model of card_sim.c
#   WORKDIR/lens_exif_sim  lens_exif rewrite.c on an in-memory card (lens_exif_sim.c)
# card_sim also runs the playback proxy and its link (proxy.c, link.c) and the import of merged
# files (import.c, merged_file.c); link_e2e.py drives the whole path from merge to delete and
# import_e2e.py the import, with four NEFs of a series.
# The camera sources are compiled unchanged; only their CALL macros are redirected to the
# host stubs, as in camera_glue_harness/run.sh.
# Usage: build.sh WORKDIR
set -eu
W="$1"
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../../../.." && pwd)"
E="$ROOT/extensions"
mkdir -p "$W/pm" "$W/inc"
cp "$E"/plugins/pixel_merge/*.h "$E"/plugins/pixel_merge/{output,proxy,link,import,merged_file,adopt}.c "$W/pm/"
ln -sfn "$E/plugins/pixel_merge/core" "$W/pm/core"
cp "$E"/sdk/storage/{card_read,card_slots,dcim_catalog,exif_ifd,dcf_jpeg,bank_file,dcim_identity}.h "$W/inc/"
cp "$E/sdk/core/photo_capture_state.h" "$W/inc/"
# The playback proxy and its link: proxy.c and link.c (copied with pm/) and the shared DCF writer.
cp "$E/sdk/storage/dcf_jpeg.c" "$W/pm/"
cp "$HERE/dcf_stubs.h" "$W/"
# link.c includes features.h, which includes the generated registry header.
cp "$HERE/../../tests/stubs_delete/feature_registry.h" "$W/inc/"
printf '#pragma once\n#include <stdint.h>\nstatic inline void z72_slave_peer_clean(const volatile void *p,uint32_t n){(void)p;(void)n;}\n' >"$W/inc/slave_peer.h"
cp "$E/sdk/core/nef_file.c" "$W/"
cp "$ROOT/tools/z7ii_pixelshift/scripts/camera_glue_harness/harness.h" "$W/"
python3 - "$W" <<'PY'
import sys
W=sys.argv[1]
def sub(p,a,b):
    s=open(p).read(); assert a in s, (p,a); open(p,'w').write(s.replace(a,b))
sub(W+'/pm/pixel_merge.h','#define WORD(a) (*(volatile z72_u32 *)(a))','#define WORD(a) harness_word(a)')
sub(W+'/pm/pixel_merge.h','#define BYTE(a) (*(volatile unsigned char *)(a))','#define BYTE(a) ((unsigned char)harness_word(a))')
sub(W+'/pm/pixel_merge.h','#define CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))','#define CALL(a,r,...) ((r (*)(__VA_ARGS__))harness_call(a))')
sub(W+'/inc/card_read.h','#define Z72_CARD_CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))','#define Z72_CARD_CALL(a,r,...) ((r (*)(__VA_ARGS__))harness_call(a))')
sub(W+'/inc/card_slots.h','#define Z72_STORAGE_CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))','#define Z72_STORAGE_CALL(a,r,...) ((r (*)(__VA_ARGS__))harness_call(a))')
sub(W+'/inc/photo_capture_state.h','static inline int z72_photo_powering_off(void)\n{','static inline int z72_photo_powering_off(void)\n{\n    extern char *getenv(const char *); return getenv("HARNESS_POWEROFF")!=0;')
# Camera addresses do not exist on the host.
sub(W+'/pm/dcf_jpeg.c','"../../plugins/pixel_merge/jpeg.h"','"jpeg.h"')
sub(W+'/pm/dcf_jpeg.c','argument<0xb0000000u || argument>0xc0000000u-sizeof(notice_payload)) return 0;',') return 0;')
sub(W+'/pm/dcf_jpeg.c',' || (argument&3u) ||\n        )',' || (argument&3u))')
sub(W+'/pm/dcf_jpeg.c','const u32 *notice=(const void *)argument;','extern u32 harness_notice[5];\n    const u32 *notice=harness_notice;')
sub(W+'/pm/dcf_jpeg.c','(u32)source<0xb0000000u || (u32)source>0xc0000000u-sizeof(path)','!source')
sub(W+'/nef_file.c','#define CALL(a,r,...) ((r (*)(__VA_ARGS__))(a))','#define CALL(a,r,...) ((r (*)(__VA_ARGS__))harness_call(a))')
PY
C="$E/plugins/pixel_merge/core"
cp "$HERE/card_sim.c" "$W/"
cp "$HERE/link_sim.c" "$HERE/import_sim.c" "$W/pm/"
sed -i.bak 's#"../dng_playback/dng_playback.h"#"dng_playback.h"#' "$W/pm/adopt.c" "$W/pm/link.c"
cp "$E/plugins/dng_playback/dng_playback.h" "$W/inc/"
for unit in proxy dcf_jpeg merged_file adopt link_sim import_sim; do
    ${HARNESS_CC:-cc} ${HARNESS_CFLAGS:--O2} -w -DZ72_PIXEL_MERGE_PEER -include "$W/harness.h" \
       -I"$W" -I"$W/inc" -I"$E/sdk/core" -I"$E/sdk/abi" -I"$E/sdk" -I"$E/sdk/playback" -I"$E/sdk/settings" -I"$E/sdk/movie" -I"$E/sdk/menu" -I"$E/sdk/display" -I"$C" -c "$W/pm/$unit.c" -o "$W/$unit.o"
done
${HARNESS_CC:-cc} ${HARNESS_CFLAGS:--O2} -pthread -w -include "$W/harness.h" -I"$W" -I"$W/inc" -I"$E/sdk/core" -I"$E/sdk/abi" -I"$E/sdk" -I"$E/sdk/playback" -I"$E/sdk/settings" -I"$E/sdk/movie" -I"$E/sdk/menu" -I"$E/sdk/display" -I"$C" \
   "$W/card_sim.c" "$W/nef_file.c" "$C/ps_common.c" "$C/ps_align.c" "$C/ps_merge.c" "$C/ps_dng.c" \
   "$C/ps_lens.c" "$W/proxy.o" "$W/dcf_jpeg.o" "$W/merged_file.o" "$W/adopt.o" "$W/link_sim.o" "$W/import_sim.o" -o "$W/card_sim"
if [ "${HARNESS_DUAL:-0}" = 1 ]; then
    bash "$HERE/dual/build.sh" "$W" "$E"
fi
if [ "${HARNESS_CARD_ONLY:-0}" = 1 ]; then exit 0; fi
. "$HERE/../sanitizer_cc.sh"
"$CC" -O1 -g -Wall -Wextra -Wno-unused-function -fsanitize=address,undefined -fno-sanitize-recover=all \
   -include "$W/harness.h" -I"$W" -I"$W/inc" -I"$E/sdk/core" -I"$E/sdk/abi" -I"$E/plugins/lens_exif" \
   "$HERE/lens_exif_sim.c" "$W/nef_file.c" "$E/plugins/lens_exif/rewrite.c" -o "$W/lens_exif_sim"
