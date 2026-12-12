#ifndef RIGOR_POLICY_H
#define RIGOR_POLICY_H

#include "buffer.h"
#include "failure.h"
#include "json.h"
#include "regex.h"
#include "text_set.h"

struct policy_module {
    struct text label;
    struct text_set allow;
    struct text_set deny_exempt;
    struct text_set allow_builtins;
    struct text_set allow_extensions;
    struct text_set third_party;
    struct text_set exports;
    struct text_set system_libs;
    bool has_exports;
    bool allow_mutable_data;
    bool owns_ui_objects;
};

struct labelled_value {
    struct text label;
    struct json_value *value;
};

struct labelled_values {
    struct labelled_value *items;
    size_t count;
};

struct policy {
    struct text_set deny;
    struct text_set trusted;
    struct policy_module *modules;
    size_t module_count;
    bool has_ram_budget;
    struct labelled_values ram_budget;
    struct labelled_values obsolete;
};

struct policy_reader {
    struct arena *arena;
    struct failure *failure;
    struct regex label;
    struct regex symbol;
    struct regex perf_name;
    struct text_set deny;
    const struct json_value *modules;
};

extern const char *const policy_guarded_builtins[];
extern const char *const policy_guarded_extensions[];
enum { POLICY_GUARDED_BUILTIN_COUNT = 5, POLICY_GUARDED_EXTENSION_COUNT = 9 };

bool policy_load(struct arena *arena, const char *path, struct policy *policy, struct failure *failure);
const struct policy_module *policy_module_find(const struct policy *policy, struct text label);
bool policy_fail(const struct policy_reader *reader, struct buffer *why);
void policy_why(const struct policy_reader *reader, struct buffer *why, const char *first, struct text second);
bool policy_names(const struct policy_reader *reader, const struct json_value *value, struct text where, struct text_set *set);
bool policy_label_names(const struct policy_reader *reader, const struct json_value *value, struct text where, struct text_set *set);
bool policy_module_parse(const struct policy_reader *reader, struct text label, const struct json_value *table,
                         struct policy_module *module);
bool policy_perf_parse(const struct policy_reader *reader, struct text label, const struct json_value *table);
const char *policy_ram_budget_beside(struct arena *arena, const char *policy_path);
bool policy_ram_budget(struct arena *arena, const char *path, struct policy *policy, struct failure *failure);

#endif
