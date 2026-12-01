#ifndef RIGOR_DECOUPLING_RUN_H
#define RIGOR_DECOUPLING_RUN_H

#include "buffer.h"
#include "decoupling_iface.h"
#include "facts.h"
#include "judge.h"

enum decoupling_rule {
    DECOUPLING_UNUSED_DEP,
    DECOUPLING_MISSING_EXPORT,
    DECOUPLING_NEEDLESS_EXPORT,
    DECOUPLING_TEST_LINKS,
    DECOUPLING_UNLEVELED,
    DECOUPLING_LIBRARY_IN_TESTS,
    DECOUPLING_BEHAVIOUR,
    DECOUPLING_RULE_COUNT
};

enum decoupling_level { LEVEL_UNIT, LEVEL_INTEGRATION, LEVEL_SIMULATION, LEVEL_UNLEVELED, LEVEL_COUNT };

enum decoupling_trait { TRAIT_MODULE = 1, TRAIT_RESTRICTED = 2, TRAIT_COMPOSITION = 4, TRAIT_CONTRACT = 8 };

struct decoupling_violation {
    struct text target;
    const char *separator;
    struct text other;
    const char *other_name;
    const char *note_name;
    const char *note;
    struct text key;
    size_t order;
};

struct decoupling_run {
    struct judge_context *context;
    struct decoupling_config config;
    struct decoupling_model head;
    struct facts_set facts;
    struct text_set *exports;
    unsigned char *traits;
    struct buffer violations[DECOUPLING_RULE_COUNT];
    size_t levels[LEVEL_COUNT];
};

extern const char *const decoupling_rules[DECOUPLING_RULE_COUNT];
extern const char *const decoupling_levels[LEVEL_COUNT];

void decoupling_violate(struct decoupling_run *run, enum decoupling_rule rule, const struct decoupling_violation *violation);
bool decoupling_is_judged(const struct decoupling_target *target);
bool decoupling_require_facts(struct decoupling_run *run);
struct text_set decoupling_wanted(const struct decoupling_run *run, const struct decoupling_target *target);
bool decoupling_uses(const struct decoupling_run *run, const struct text_set *wanted, struct text dep);
bool decoupling_outside(const struct decoupling_run *run, const struct decoupling_target *target, struct text_set *outside);
bool decoupling_has_state(const struct decoupling_run *run, const struct decoupling_target *target);
bool decoupling_judge_deps(struct decoupling_run *run);
void decoupling_judge_tests(struct decoupling_run *run);
void decoupling_judge_contracts(struct decoupling_run *run);
bool decoupling_judge_baseline(struct decoupling_run *run, const char *path, size_t extra_frames);
bool decoupling_paths(struct pyaccess access, const struct json_value *value, struct text_list *paths);
bool decoupling_base_model(struct judge_context *context, bool builds_read, struct decoupling_model *model);
bool decoupling_judge_interfaces(struct decoupling_run *run, struct json_value *frozen);

#endif
