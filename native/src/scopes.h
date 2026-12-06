#ifndef RIGOR_SCOPES_H
#define RIGOR_SCOPES_H

#include "globs.h"
#include "judge.h"

enum scope_kind {
    SCOPE_LIBRARY,
    SCOPE_DRIVER,
    SCOPE_HOST_CORE,
    SCOPE_SUBSYSTEM,
    SCOPE_SYSTEM_PART,
    SCOPE_GENERIC_MODULE,
    SCOPE_SYSTEM,
    SCOPE_KIND_COUNT
};

enum scope_list_kind { SCOPE_LIST_DATA, SCOPE_LIST_HOST_ONLY, SCOPE_LIST_SIM_ONLY, SCOPE_LIST_COUNT };

enum scope_cap {
    SCOPE_CAP_SYSTEM_SUBSYSTEMS,
    SCOPE_CAP_SUBSYSTEM_MODULES,
    SCOPE_CAP_MODULE_LINES,
    SCOPE_CAP_DRIVER_LINES,
    SCOPE_CAP_HOST_CORE_LINES,
    SCOPE_CAP_SYSTEM_PART_MODULES,
    SCOPE_CAP_COUNT
};

struct scope {
    struct text name;
    enum scope_kind kind;
    struct glob *paths;
    size_t path_count;
    struct text *patterns;
    size_t part_directory;
    struct text system;
    size_t system_index;
    struct text application;
    size_t application_index;
    struct text catalog;
};

struct scope_list {
    struct glob *patterns;
    size_t count;
};

struct scope_place {
    struct text package;
    struct path_parts parts[2];
};

struct scope_file {
    struct text *applications;
    struct text *binaries;
    size_t application_count;
    long long caps[SCOPE_CAP_COUNT];
    struct scope *scopes;
    size_t count;
    struct scope_list lists[SCOPE_LIST_COUNT];
};

struct scope_entry {
    struct text package;
    struct text name;
    long long lines;
};

struct scope_entries {
    struct scope_entry *items;
    size_t count;
};

struct scope_module {
    struct text package;
    const struct scope_entry *targets;
    size_t target_count;
    long long code_lines;
    size_t scope;
};

struct scope_modules {
    struct scope_module *items;
    size_t count;
};

bool scopes_refuse(struct judge_context *context, const char *before, struct text what);
size_t scopes_find(const struct scope_file *file, struct text name, enum scope_kind kind);
const char *scopes_kind_name(enum scope_kind kind);
bool scopes_has_system(enum scope_kind kind);
bool scopes_only_keys(struct judge_context *context, const struct json_value *table, const char *const *keys, size_t count);
bool scopes_read_lists(struct judge_context *context, const struct json_value *document, struct scope_file *file);
bool scopes_read_catalog(struct judge_context *context, const struct json_value *table, struct scope *scope);
bool scopes_read_file(struct judge_context *context, const struct json_value *document, struct scope_file *file);
bool scopes_read_modules(struct judge_context *context, const struct json_value *document, struct scope_modules *modules);
const char *scopes_list_name(enum scope_list_kind kind);
void scopes_place(struct arena *arena, struct text package, struct scope_place *place);
bool scopes_patterns_match(const struct glob *patterns, size_t count, const struct path_parts parts[2]);
bool scopes_match(struct judge_context *context, const struct scope_file *file, const struct scope_place *place, size_t *found);
bool scopes_assign(struct judge_context *context, const struct scope_file *file, struct scope_modules *modules);
bool scopes_check_binaries(struct judge_context *context, const struct scope_file *file, const struct json_value *document,
                           const struct scope_modules *modules);
void scopes_findings(struct judge_context *context, const struct scope_file *file, const struct scope_modules *modules);
bool scopes_check(struct judge_context *context, const struct json_value *scope_document, const struct json_value *modules_document);

#endif
