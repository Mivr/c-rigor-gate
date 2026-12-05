#ifndef RIGOR_GATES_H
#define RIGOR_GATES_H

#include "text.h"

enum role_kind { ROLE_REQUIRED, ROLE_OPTIONAL };

enum { MAX_ROLES = 12 };

struct role_spec {
    const char *name;
    enum role_kind kind;
};

struct judge_context;

typedef bool judge_function(struct judge_context *context);

struct gate_spec {
    const char *name;
    judge_function *judge;
    struct role_spec roles[MAX_ROLES];
};

const struct gate_spec *gate_find(const char *name);
size_t gate_count(void);
const struct gate_spec *gate_at(size_t index);
bool gate_is_implemented(const struct gate_spec *gate);
size_t gate_role_count(const struct gate_spec *gate);
bool gate_role_is_required(const struct gate_spec *gate, struct text role);

#endif
