#ifndef RIGOR_SYMBOLS_H
#define RIGOR_SYMBOLS_H

#include "judge.h"
#include "policy.h"
#include "symbols_kinds.h"
#include "third_party.h"

struct symbol_owner {
    struct text symbol;
    struct text dep;
    size_t order;
};

struct symbol_owners {
    struct symbol_owner *items;
    size_t count;
};

struct symbols_target {
    struct judge_context *context;
    const struct facts *facts;
    const struct policy_module *module;
    const struct policy *policy;
    const struct third_party *third;
    struct symbol_owners allowed;
    struct text_set own;
    const struct text_set *reserved;
    bool fuzz_linked;
    const struct kind_map *kinds;
};

const struct symbol_owner *symbol_owner_find(const struct symbol_owners *owners, struct text symbol);
void symbol_owners_finish(struct symbol_owners *owners);
void symbols_target_findings(const struct symbols_target *target);
void symbols_kind_findings(const struct symbols_target *target);
struct text_set symbols_unit_references(struct arena *arena, const struct facts_unit *unit);
bool symbols_fuzz_hooks_judged(const struct symbols_target *target);
struct json_value *symbols_finding(struct judge_context *context, const char *rule, struct text target);
bool symbols_ram_findings(struct judge_context *context, const struct facts_split *split, const struct policy *policy);
bool symbols_thread_findings(struct judge_context *context, const struct facts_set *facts, const struct json_value *threads);

#endif
