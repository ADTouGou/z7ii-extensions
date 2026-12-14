/* SPDX-License-Identifier: MIT */
#ifndef Z72_SUBJECT_AF_FOLLOW_H
#define Z72_SUBJECT_AF_FOLLOW_H

#include "subject_af_match.h"

/* Both structures are accessed under result_lock. Inference only submits a seed. */
static struct {
    struct subject_patch patch;
    struct z72_subject_af_hit hit;
    struct z72_subject_af_eye eye;
    u32 epoch,tick,eye_tick;
    int valid;
} follow_seed;
static struct {
    struct subject_patch patch;
    unsigned char anchor[SUBJECT_TRACK_POINTS];
    struct z72_subject_af_hit hit;
    u32 epoch,seed_tick,good_tick,attempt_tick;
    int valid,failed,vx,vy;
} follow_track;

static struct {
    struct z72_subject_af_hit hit;
    u32 epoch,tick;
} recent;

#ifdef Z72_BIRD_S4
/* Under result_lock. A body continuation cannot refresh its own anchor. */
static struct { u32 epoch,tick,x,y; } bird_head;
#endif

static void subject_follow_hint(const struct z72_subject_af_detector *detector,u32 epoch,u32 tick)
{
    if (__atomic_exchange_n(&result_lock,1,__ATOMIC_ACQUIRE)) return;
    if (follow_track.valid && follow_track.epoch==epoch && tick-follow_track.good_tick<=SUBJECT_TRACK_GRACE)
        detector->hint(follow_track.patch.x,follow_track.patch.y);
    else if (!follow_seed.valid || follow_seed.epoch!=epoch) detector->hint(-1,0);
    STORE(result_lock,0);
}

static void subject_follow_offer(const struct z72_subject_af_detector *detector,u32 epoch,u32 source,
                                 u32 completed,const unsigned char *pixels,const struct z72_subject_af_hit *hit,
                                 int retry)
{
    if (completed-source>MAX_SOURCE_MS) return;
    struct subject_patch patch;
    patch.x=(u32)hit->x*FACE_WIDTH>>16;
    patch.y=(u32)hit->y*FACE_HEIGHT>>16;
    patch.side=subject_patch_limit((int)((u32)hit->width*FACE_WIDTH>>16),12,detector->max_patch);
    int sampled=subject_patch_sample(pixels,patch.x,patch.y,patch.side,patch.pixels);
    int preview=detector->fresh_fallback!=0;
#ifdef Z72_BIRD_S4
    if (detector->eye) preview=1;
#endif
    if (!sampled && !preview) return;
    /* The stock AF callback may be confirming a track as the reply arrives.
     * The worker can yield briefly without holding up that callback. */
    for (unsigned waits=0;__atomic_exchange_n(&result_lock,1,__ATOMIC_ACQUIRE);++waits) {
        if (!retry || waits==3u || z72_subject_af_tick()-completed>=4u) return;
        if (!z72_subject_af_current(epoch)) return;
        NATIVE(0x103dc539u,void,u32)(1u);
    }
    if (epoch==LOAD(generation)) {
#ifdef Z72_BIRD_S4
        if (detector->eye) {
            u32 target=detector->eye->point.target;
            if (target==Z72_BIRD_BODY_FOLLOW) {
                if (bird_head.epoch!=epoch || completed-bird_head.tick>350u ||
                    subject_patch_abs(patch.x-(int)bird_head.x)>(int)((u32)hit->width*FACE_WIDTH>>17) ||
                    subject_patch_abs(patch.y-(int)bird_head.y)>(int)((u32)hit->height*FACE_HEIGHT>>17)) {
                    STORE(result_lock,0);
                    return;
                }
            }
            if (target==Z72_BIRD_HEAD && sampled)
                bird_head=(__typeof__(bird_head)){epoch,source,patch.x,patch.y};
            follow_seed.valid=0;
        }
#endif
        if (preview) {
            recent.hit=*hit;
            recent.epoch=epoch;
            recent.tick=source;
        }
        if (sampled) {
            follow_seed.patch=patch;
            follow_seed.hit=*hit;
            if (detector->eye) {
                follow_seed.eye=detector->eye->point;
                follow_seed.eye_tick=source;
            }
            follow_seed.epoch=epoch;
            follow_seed.tick=completed;
            follow_seed.valid=1;
        }
    }
    STORE(result_lock,0);
}

static void subject_follow_update(u32 epoch,u32 tick,const unsigned char *image,const struct z72_subject_af_roi *roi)
{
    struct subject_patch_match match;
    if (follow_track.valid && (follow_track.epoch!=epoch || tick-follow_track.good_tick>SUBJECT_TRACK_GRACE ||
                             !z72_subject_af_contains(roi,follow_track.patch.x,follow_track.patch.y)))
        follow_track.valid=0;
    if (follow_track.valid && tick-follow_track.attempt_tick>=SUBJECT_TRACK_INTERVAL) {
        follow_track.attempt_tick=tick;
        int matched=subject_patch_track(image,&follow_track.patch,follow_track.anchor,follow_track.vx,follow_track.vy,
                                    SUBJECT_TRACK_RADIUS,&match);
        if (matched && !z72_subject_af_contains(roi,match.x,match.y)) {
            follow_track.valid=0;
        } else if (matched) {
            follow_track.vx=subject_patch_limit(match.x-follow_track.patch.x,-6,6);
            follow_track.vy=subject_patch_limit(match.y-follow_track.patch.y,-6,6);
            subject_patch_update(&follow_track.patch,&match);
            follow_track.good_tick=tick;
            follow_track.failed=0;
        } else if (++follow_track.failed>=2) follow_track.valid=0;
    }
    if (follow_seed.valid && follow_seed.epoch==epoch) {
        u32 age=tick-follow_seed.tick;
        /* A GUI callback that began before the worker finished must not consume the seed. */
        if (age<0x80000000u) {
            follow_seed.valid=0;
            if (age<=SUBJECT_TRACK_GRACE &&
                subject_patch_track(image,&follow_seed.patch,0,0,0,SUBJECT_TRACK_LATE_RADIUS,&match) &&
                z72_subject_af_contains(roi,match.x,match.y) &&
                (!follow_track.valid || (subject_patch_abs(match.x-follow_track.patch.x)<=12 &&
                                        subject_patch_abs(match.y-follow_track.patch.y)<=12))) {
                follow_track.patch=follow_seed.patch;
                follow_track.patch.x=match.x;
                follow_track.patch.y=match.y;
                for (unsigned i=0;i<SUBJECT_TRACK_POINTS;++i)
                    follow_track.patch.pixels[i]=follow_track.anchor[i]=match.pixels[i];
                follow_track.hit=follow_seed.hit;
                follow_track.epoch=epoch;
                follow_track.seed_tick=follow_track.good_tick=follow_track.attempt_tick=tick;
                follow_track.valid=1;
                follow_track.failed=follow_track.vx=follow_track.vy=0;
            }
        }
    } else follow_seed.valid=0;
    if (follow_track.valid && tick-follow_track.seed_tick>SUBJECT_TRACK_EXPIRE)
        follow_track.valid=0;
}

static int subject_follow_read(const struct z72_subject_af_detector *detector,u32 epoch,u32 tick,const unsigned char *image,
                               const struct z72_subject_af_roi *roi,struct z72_subject_af_hit *hit,
                               struct z72_subject_af_eye *eye)
{
    if (__atomic_exchange_n(&result_lock,1,__ATOMIC_ACQUIRE)) return 0;
    if (epoch!=LOAD(generation)) {
        STORE(result_lock,0);
        return 0;
    }
#ifdef Z72_BIRD_S4
    if (detector->peer_model==Z72_SUBJECT_AF_BIRD) {
        /* Preview reads a bounded snapshot, never the camera's gray plane.
         * Only a freshly matched frame can enter the AF candidate table. */
        if (!image) {
            if ((epoch&AREA_MASK)==Z72_SUBJECT_AF_AUTO &&
                (NATIVE(0x1022cfa7u,u32,u32)(0x5au) || NATIVE(0x1022cfa7u,u32,u32)(0x58u))) {
                int matched=auto_candidate.epoch==epoch && tick-auto_candidate.tick<=SUBJECT_TRACK_GRACE;
                if (matched) *hit=auto_candidate.hit;
                STORE(result_lock,0);
                return matched;
            }
            int valid=recent.epoch==epoch && tick-recent.tick<=FRESH_SOURCE_MS+CAPTURE_INTERVAL_MS &&
                z72_subject_af_contains(roi,(u32)recent.hit.x*FACE_WIDTH>>16,(u32)recent.hit.y*FACE_HEIGHT>>16);
            if (valid) *hit=recent.hit;
            STORE(result_lock,0);
            return valid;
        }
        /* Avoid a displacement search on the uncached native AF plane while
         * Nikon owns the frame. Recheck one patch against the source frame. */
        int fresh=follow_seed.valid && follow_seed.epoch==epoch &&
            tick-follow_seed.eye_tick<=FRESH_SOURCE_MS &&
            z72_subject_af_contains(roi,follow_seed.patch.x,follow_seed.patch.y);
        if (!fresh) {
            STORE(result_lock,0);
            return 0;
        }
        struct subject_patch patch=follow_seed.patch;
        *hit=follow_seed.hit;
        if (eye) *eye=follow_seed.eye;
        STORE(result_lock,0);
        unsigned char probe[SUBJECT_TRACK_POINTS];
        return subject_patch_sample(image,patch.x,patch.y,patch.side,probe) &&
               subject_patch_error(probe,patch.pixels)<=10*SUBJECT_TRACK_POINTS;
    }
#endif
    if (follow_track.valid && follow_track.epoch==epoch && tick-follow_track.good_tick>=0x80000000u)
        tick=follow_track.good_tick;
    if (image) subject_follow_update(epoch,tick,image,roi);
    int valid=follow_track.valid && follow_track.epoch==epoch &&
        tick-follow_track.good_tick<=SUBJECT_TRACK_GRACE && tick-follow_track.seed_tick<=SUBJECT_TRACK_EXPIRE &&
        z72_subject_af_contains(roi,follow_track.patch.x,follow_track.patch.y);
    if (valid) {
        *hit=follow_track.hit;
        hit->x=z72_subject_af_fraction(follow_track.patch.x,FACE_WIDTH);
        hit->y=z72_subject_af_fraction(follow_track.patch.y,FACE_HEIGHT);
    } else if (detector->fresh_fallback && recent.epoch==epoch && tick-recent.tick<=detector->fresh_fallback &&
        z72_subject_af_contains(roi,(u32)recent.hit.x*FACE_WIDTH>>16,(u32)recent.hit.y*FACE_HEIGHT>>16)) {
        *hit=recent.hit;
        valid=1;
    }
    STORE(result_lock,0);
    return valid;
}

#endif
