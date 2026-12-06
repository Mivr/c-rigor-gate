#ifndef RIGOR_SYMBOLS_KINDS_H
#define RIGOR_SYMBOLS_KINDS_H

#include "judge.h"
#include "third_party.h"

enum target_kind { KIND_NONE, KIND_MODULE, KIND_GENERIC_MODULE, KIND_LIBRARY, KIND_DATA, KIND_DRIVER, KIND_HOST_CORE };

struct kind_entry {
    struct text label;
    const struct facts *facts;
    enum target_kind kind;
    bool host_only;
    bool sim_only;
    bool in_system;
    bool in_generic;
    bool catalog;
    bool part;
    bool fixture;
    bool exempt;
    size_t owner;
};

struct kind_map {
    struct kind_entry *items;
    size_t count;
};

bool symbols_kinds_build(struct judge_context *context, const struct json_value *scopes, const struct facts_list *products,
                         struct kind_map *map);
const struct kind_entry *symbols_kinds_find(const struct kind_map *map, struct text label);
const char *symbols_kind_name(enum target_kind kind);
bool symbols_kinds_pure(struct text symbol);
bool symbols_kind_is_pure(enum target_kind kind);

#endif
