#ifndef RIGOR_SEMANTIC_TABLE_H
#define RIGOR_SEMANTIC_TABLE_H

#include "policy.h"

struct semantic_subject {
    struct text name;
    const struct policy_module *module;
    const struct policy *policy;
    struct text kind;
};

const char *semantic_guarded_keyword(struct text name);
bool semantic_kind_exempt(struct text kind);
bool semantic_is_shape_fact(struct text name);
struct text semantic_normalise_attribute(struct text name);
bool semantic_attribute_guarded(struct text name);
bool semantic_attribute_forbidden(struct text name);
bool semantic_extension_allowed(const char *extension, const struct policy_module *module);
extern const char semantic_unknown[];

const char *semantic_identifier_rule(struct semantic_subject subject);

#endif
