/* SPDX-License-Identifier: MIT */
/* Standalone Q9 reference for the two-eye student. Input is a 32x32 grayscale crop. */
#define Z72_AF_FULL_FRAME
#include "bird_fixed_infer.h"
#include "pet_eye_weights.h"

#define EYE_GRID 16
#define EYE_CHANNELS 24
#define EYE_BLOCKS 6
static _Alignas(4) int16_t eye_input[EYE_GRID*EYE_GRID*EYE_CHANNELS];
static _Alignas(4) int16_t eye_hidden[EYE_GRID*EYE_GRID*EYE_CHANNELS];

#if defined(_WIN32)
#define EYE_EXPORT __declspec(dllexport)
#else
#define EYE_EXPORT __attribute__((visibility("default")))
#endif

static int bird_fixed_parallel(const int16_t *src,int16_t *dst,unsigned w,unsigned h,
                               const struct bird_fixed_layer *layer,int relu)
{
    (void)src;
    (void)dst;
    (void)w;
    (void)h;
    (void)layer;
    (void)relu;
    return 0;
}

/* Returns 512 int16 Q9 logits: two channels for each row-major 16x16 cell. */
EYE_EXPORT void pet_eye_replay(const unsigned char *pixels,int16_t out[2*16*16])
{
    int16_t *input=eye_input;
    int16_t *hidden=eye_hidden;
    for (unsigned y=0;y<16;++y) for (unsigned x=0;x<16;++x) {
        int16_t *v=input+(y*16+x)*4;
        const unsigned char *p=pixels+(2*y)*32+2*x;
        /* pixel_unshuffle(2) assigns channels in row-major block order. */
        v[0]=(int)p[0]*4-512;
        v[1]=(int)p[1]*4-512;
        v[2]=(int)p[32]*4-512;
        v[3]=(int)p[33]*4-512;
    }
    bird_fixed_conv(input,hidden,16,16,pet_eye_layers,1);
    for (unsigned layer=1;layer<1+2*EYE_BLOCKS;layer+=2) {
        bird_fixed_conv(hidden,input,16,16,pet_eye_layers+layer,1);
        bird_fixed_conv(input,hidden,16,16,pet_eye_layers+layer+1,1);
    }
    bird_fixed_conv(hidden,bird_cascade_output,16,16,pet_eye_layers+1+2*EYE_BLOCKS,0);
    for (unsigned i=0;i<2*16*16;++i) out[i]=bird_cascade_output[i];
}

/* Uniform module entry point for the Cortex-A7 Unicorn parity check. */
EYE_EXPORT void z72_main(const unsigned char *pixels,int16_t out[2*16*16])
{
    pet_eye_replay(pixels,out);
}
