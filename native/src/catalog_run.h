#ifndef RIGOR_CATALOG_RUN_H
#define RIGOR_CATALOG_RUN_H

#include "approvals.h"
#include "catalog_lock.h"
#include "gitfacts.h"
#include "judge.h"
#include "structure_data.h"

struct catalog_item {
    struct text name;
    struct text source;
    struct text target;
    struct text lock;
};

struct catalog_list {
    struct catalog_item *items;
    size_t count;
};

struct catalog_sides {
    const struct catalog_item *item;
    const struct json_value *scan;
    size_t hashed;
    bool scan_clean;
    bool has_head;
    struct text head_bytes;
    struct text head_problem;
    struct catalog_lock head;
    bool has_base;
    struct catalog_lock base;
};

struct catalog_run {
    struct judge_context *context;
    struct catalog_list list;
    const char *scans;
    const char *tree;
    struct gitfacts facts;
    struct structure_set structures;
    const struct json_value *base_locks;
    struct approval_set approvals;
    const struct json_value *plan;
    const bool *test_only;
};

bool catalog_refuse(struct judge_context *context, const char *why, struct text what);
struct json_value *catalog_judge_finding(struct catalog_run *run, const char *rule, enum severity severity, struct text scope);
bool catalog_list_read(struct judge_context *context, const char *path, struct catalog_list *list);
bool catalog_read_side(struct catalog_run *run, const struct catalog_item *item, const char *name, struct json_value **document);
bool catalog_read_scan(struct catalog_run *run, const struct catalog_item *item, struct catalog_sides *sides);
bool catalog_confirmed(struct catalog_run *run, const struct catalog_sides *sides, bool *trusted);
void catalog_scan_findings(struct catalog_run *run, const struct catalog_sides *sides);
bool catalog_read_locks(struct catalog_run *run, struct catalog_sides *sides);
bool catalog_compare(struct catalog_run *run, const struct catalog_sides *sides, bool trusted);
void catalog_ranges_compare(struct catalog_run *run, const struct catalog_sides *sides, size_t index);
bool catalog_unlisted(struct catalog_run *run);
bool catalog_casts(struct catalog_run *run);
bool catalog_removed(struct catalog_run *run);
bool catalog_plan_load(struct judge_context *context, struct catalog_run *run);
bool catalog_built(struct catalog_run *run, const struct catalog_item *item);
const bool *catalog_test_only(struct arena *arena, const struct structure_set *set);

#endif
