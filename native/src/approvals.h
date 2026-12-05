#ifndef RIGOR_APPROVALS_H
#define RIGOR_APPROVALS_H

#include "judge.h"

enum approval_field {
    APPROVAL_KIND,
    APPROVAL_SCOPE,
    APPROVAL_REASON,
    APPROVAL_REPO_SHA,
    APPROVAL_STEM,
    APPROVAL_FIELD_COUNT
};

struct approval {
    struct json_value *fields[APPROVAL_FIELD_COUNT];
    size_t position;
};

struct approval_set {
    struct approval *valid;
    size_t count;
    const struct approval **by_scope;
    size_t scoped;
    const struct json_value *problems;
};

struct approval_stems {
    struct json_value **items;
    size_t count;
};

bool approvals_load_resolved(struct judge_context *context, const char *path, struct approval_set *set);
bool approvals_take_resolved(struct judge_context *context, const struct json_value *document, struct approval_set *set);
const struct approval *approvals_covering(const struct approval_set *set, const char *kind, struct text scope);
void approvals_stems_start(struct arena *arena, struct approval_stems *used, size_t capacity);
bool approvals_use(struct judge_context *context, struct approval_stems *used, const struct approval *approval);
bool approvals_sorted_stems(struct judge_context *context, const struct approval_stems *used, struct json_value **list);

#endif
