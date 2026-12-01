#ifndef RIGOR_SUPPRESSIONS_H
#define RIGOR_SUPPRESSIONS_H

#include "approvals.h"
#include "buffer.h"
#include "gitfacts.h"
#include "patterns.h"
#include "text_set.h"

struct suppressions {
    struct judge_context *context;
    struct gitfacts facts;
    struct approval_set approvals;
    struct pattern_set patterns;
    struct approval_stems used;
    size_t used_capacity;
    struct buffer seen;
    struct text_set seen_set;
    bool *hits;
};

struct violation {
    struct text shown;
    long long line;
    size_t pattern;
};

bool suppressions_violation(struct suppressions *state, const struct violation *violation, const char *rule);
struct text suppressions_seen_key(struct arena *arena, const struct violation *violation);
bool suppressions_change(struct suppressions *state, const struct git_change *change);

#endif
