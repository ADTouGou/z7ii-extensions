/* SPDX-License-Identifier: MIT */
#include "wide_subject.h"

static const struct wide_subject_provider *providers[WIDE_SUBJECT_COUNT-WIDE_SUBJECT_BIRDS];

int wide_register_subject(unsigned id,const struct wide_subject_provider *provider)
{
    if (id<WIDE_SUBJECT_BIRDS || id>=WIDE_SUBJECT_COUNT || wide_subject_provider(id)) return 0;
    providers[id-WIDE_SUBJECT_BIRDS]=provider;
    return 1;
}

const struct wide_subject_provider *wide_subject_provider(unsigned id)
{
    return id>=WIDE_SUBJECT_BIRDS && id<WIDE_SUBJECT_COUNT ? providers[id-WIDE_SUBJECT_BIRDS] : 0;
}
