# SPDX-License-Identifier: MIT
"""Compare date stamp pixels and image restoration against stock v0.48.0.

Run python -B extensions/tests/stamp_render.py with a C11 compiler. Outside a
Git checkout, pass --reference PATH to the original date_stamp/render.c.
The native encoder, ARM cache instructions and camera timing are not emulated.
"""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


ROOT = Path(__file__).resolve().parents[2]
RENDER = "extensions/plugins/date_stamp/render.c"
BASE = "83b73185aa3d680e2e541e27642f8d8341dd7355"

HEADER = r"""
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "stamp.h"
typedef unsigned char byte;
typedef uint32_t u32;

/* Use native addresses for the two NV16 planes on a 64-bit host. */
struct z72_xpan_nv16 {
    uint16_t width,height,pitch_y,pitch_uv;
    uintptr_t y,uv;
};
struct frame {
    struct z72_xpan_nv16 shape;
    struct stamp_style style;
    unsigned orientation,preview,cached,preset;
    byte date[7];
};
enum { GUARD=64, MAX_FRAME=2*8320*5504+3*GUARD };
extern unsigned test;
#define CHECK(expr) do { if (!(expr)) { \
    fprintf(stderr,"FAIL %s:%d case %u: %s\n",__FILE__,__LINE__,test,#expr); \
    exit(1); } } while (0)
"""

WRAPPER = r"""
int RENDERER(const struct frame *f,byte *out,byte *expected,unsigned bytes)
{
    struct stamp_plan p;
    struct stamp_surface image={.shape=f->shape,.cy=f->cached,.cuv=f->cached};
    if (!plan_stamp(&p,&image.shape,&f->style,f->date,f->orientation,f->preview)) return 0;

    unsigned n=backup_plane_bytes(&p);
    CHECK(n && n<=BACKUP_BYTES);
    CHECK(p.left<p.right && p.right<=f->shape.width && !(p.left&1) && !(p.right&1));
    CHECK(p.top<p.bottom && p.bottom<=f->shape.height);

    static _Alignas(64) byte backup[2*BACKUP_BYTES+2*GUARD];
    memset(backup,0xa5,2*n+2*GUARD);
    byte *y=backup+GUARD,*uv=y+n;
    copied=0;
    transfer(&image,&p,&f->style,y,uv,0);
    unsigned saved=copied;
    CHECK(saved<=2*n);
    if (BASELINE) CHECK(saved==2*n);
    if (!BASELINE && f->preset && !f->orientation && !f->style.glow &&
        f->shape.width==8256 && f->shape.height==5504) {
        CHECK(saved>0 && saved<n);
        printf("Full-size preset %u, NV16 backup bytes: %u -> %u\n",f->preset,2*n,saved);
    }
    if (BASELINE) memcpy(expected,out,bytes);
    else if (memcmp(expected,out,bytes)) {
        unsigned i=0;
        while (i<bytes && expected[i]==out[i]) ++i;
        fprintf(stderr,"case %u byte %u: stock %u, new %u\n",test,i,expected[i],out[i]);
        exit(1);
    }
    transfer(&image,&p,&f->style,y,uv,1);
    CHECK(copied==2*saved);
    for (unsigned i=0;i<GUARD;++i) CHECK(backup[i]==0xa5 && uv[n+i]==0xa5);
    return 1;
}
"""

CHECKS = r"""
int baseline(const struct frame *,byte *,byte *,unsigned);
int candidate(const struct frame *,byte *,byte *,unsigned);
unsigned test;
static unsigned stamped;
static _Alignas(64) byte original[MAX_FRAME+512],out[MAX_FRAME],expected[MAX_FRAME];

static void compare(struct frame f,unsigned w,unsigned h,unsigned py,unsigned puv,int valid)
{
    ++test;
    unsigned ny=(h-1)*py+w,nu=(h-1)*puv+w;
    /* A pitched crop only owns the visible part of its last row. Include
     * inter-plane guards, unused row tails and the frame edges in memcmp. */
    unsigned off=((GUARD+ny+63)&~63u)+GUARD,bytes=off+nu+GUARD;
    CHECK(bytes<=MAX_FRAME);
    f.shape=(struct z72_xpan_nv16){w,h,py,puv,(uintptr_t)(out+GUARD),(uintptr_t)(out+off)};
    f.cached=!((py|puv)&31);
    const byte *src=original+(test%8)*64;
    memcpy(out,src,bytes);
    int ok=baseline(&f,out,expected,bytes);
    CHECK(ok==valid && !memcmp(out,src,bytes));
    if (ok) {
        CHECK(memcmp(expected,src,bytes));
        ++stamped;
    }
    CHECK(candidate(&f,out,expected,bytes)==ok);
    CHECK(!memcmp(out,src,bytes));
}

int main(void)
{
    u32 state=0xc0ffee;
    for (unsigned i=0;i<sizeof original;++i) {
        state=state*1664525u+1013904223u;
        original[i]=state>>24;
    }
    struct frame f={.date={0xe8,7,2,29,23,59,58}};
    for (unsigned r=0;r<3;++r) {
        f.orientation=r;
        f.preview=0;
        for (unsigned preset=STAMP_DATE;preset<=STAMP_RECORD;++preset) {
            z72_stamp_preset(preset,&f.style);
            f.preset=preset;
            compare(f,8256,5504,8256,8256,1);
            compare(f,8256,3072,8320,8256,1);
        }
        f.preset=0;
        /* Include the maximum format width, separators and narrow digits. */
        for (unsigned k=0;k<2;++k) {
            char wide[]="format=YYYY/MM/DD HH:mm:ss 'YY MM -\ncolor=#79C3A5";
            char narrow[]="format=ss\ncolor=#0102ff";
            u32 rgb;
            CHECK(z72_stamp_parse(k ? narrow : wide,&f.style,&rgb));
            f.style.size=6;
            f.style.glow=1;
            compare(f,8256,5504,8256,8256,1);
            if (r && !k) {
                f.preview=1;
                compare(f,320,213,321,339,0);  /* portrait too narrow for 28 glyphs */
            }
            for (unsigned size=1;size<=6;++size) for (unsigned font=0;font<2;++font)
            for (unsigned glow=0;glow<2;++glow) for (unsigned pos=0;pos<6;++pos) {
                f.style.size=size;
                f.style.font=font;
                f.style.glow=glow;
                f.style.margin=pos==5 ? 15 : 0;
                f.style.horizontal=pos>=4 ? 37 : (pos&1)*100;
                f.style.vertical=pos>=4 ? 91 : (pos>>1)*100;
                f.style.opacity=(byte[]){255,3,128,254,191,65}[pos];
                f.preview=1;
                compare(f,320,pos==5 ? 319 : 225,321,339,1);
                compare(f,672,448,704,672,1);
                f.preview=0;
                compare(f,1120,745,1152,1184,1);
            }
        }
    }
    /* 27 glyphs at unit 14 reach the longest row allowed by the backup cap. */
    char longest[]="format=YYYY/MM/DD HH:mm:ss 'YY MM-\nglow=on";
    u32 rgb;
    CHECK(z72_stamp_parse(longest,&f.style,&rgb));
    f.orientation=0;
    f.style.horizontal=51;
    compare(f,8256,4800,8256,8256,1);

    /* At 6%, these spans give every remaining scale through 33 pixels per
     * grid cell. Keep a two-digit stamp so the backup cap never reduces it. */
    char seconds[]="format=ss\nsize=6%";
    CHECK(z72_stamp_parse(seconds,&f.style,&rgb));
    for (unsigned u=5;u<=33;++u) {
        unsigned w=((u*1000+5)/6+1)&~1u;
        f.orientation=u%3;
        f.style.font=(u>>1)&1;
        f.style.horizontal=(u*19)%101;
        f.style.vertical=(u*43)%101;
        f.date[6]=u;
        z72_stamp_set_color(&f.style,u*123457u);
        compare(f,w,w-1,w+1,w+3,1);
    }
    /* Reuse the layout across different frames, seconds and midnight. */
    z72_stamp_preset(STAMP_RECORD,&f.style);
    for (unsigned r=0;r<3;++r) {
        f.orientation=r;
        for (unsigned i=0;i<22;++i) {
            f.date[2]=i<4 ? 2 : 3; f.date[3]=i<4 ? 29 : 1;
            f.date[4]=i<4 ? 23 : 0; f.date[5]=i<4 ? 59 : 0;
            f.date[6]=((58+i/2)%60);
            compare(f,1920,1280,1920,1920,1);
        }
    }
    f.date[2]=2; f.date[3]=30;
    compare(f,1920,1280,1920,1920,0);
    f.date[3]=29;
    compare(f,64,48,64,64,0);
    f.orientation=3;
    compare(f,640,480,640,640,0);
    printf("PASS date stamp vs v0.48.0: %u pixel-exact NV16 frames and restores, %u expected rejections\n",
           stamped,test-stamped);
    return 0;
}
"""


def renderer(source, name):
    """Keep the actual planner, renderer and transfer loop in each translation unit."""
    def section(start, end):
        a = source.index(start)
        return source[a:source.index(end, a)]

    code = (section("enum { COLS=", "void z72_stamp_publish") +
            section("static int date_text(", "static int plane(") +
            section("struct stamp_surface {", "static int overlaps(") +
            "static void cache_row(byte *address,u32 bytes,int clean) {}\n" +
            section("static void cache_row(", "static u32 stamp_encode(").split("\n}", 1)[1])
    code = code.replace('__attribute__((target("hwdiv")))', "")
    code = code.replace('__asm__ volatile("dsb sy" ::: "memory");', "")
    # Count bytes on the actual backup and restore paths, excluding cache maintenance.
    code = code.replace("static void transfer(", """
static unsigned copied;
#define copy(to,from,count) (copied+=(count),copy(to,from,count))
static void transfer(""")
    return HEADER + code + WRAPPER.replace("RENDERER", name).replace("BASELINE", str(int(name == "baseline")))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path)
    parser.add_argument("--sanitize", action="store_true", help="Trap undefined behaviour with GCC or Clang")
    args = parser.parse_args()
    original = (args.reference.read_text(encoding="utf-8") if args.reference else
                subprocess.check_output(["git", "show", f"{BASE}:{RENDER}"], cwd=ROOT, text=True,
                                        encoding="utf-8"))
    path = ROOT / RENDER
    cc = os.environ.get("CC") or shutil.which("cc") or "gcc"
    with tempfile.TemporaryDirectory() as directory:
        tmp = Path(directory)
        for name, src in (("baseline", original), ("candidate", path.read_text(encoding="utf-8"))):
            (tmp / f"{name}.c").write_text(renderer(src, name), encoding="utf-8")
        (tmp / "checks.c").write_text(HEADER + CHECKS, encoding="utf-8")
        exe = tmp / "check.exe"
        flags = ["-fsanitize=undefined", "-fsanitize-undefined-trap-on-error"] if args.sanitize else []
        subprocess.run([cc, "-O2", "-std=c11", *flags, "-I", path.parent, path.with_name("style.c"),
                        "checks.c", "baseline.c", "candidate.c", "-o", exe], cwd=tmp, check=True)
        subprocess.run([exe], cwd=tmp, check=True)


if __name__ == "__main__":
    main()
