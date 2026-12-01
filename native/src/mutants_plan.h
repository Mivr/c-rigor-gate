#ifndef RIGOR_MUTANTS_PLAN_H
#define RIGOR_MUTANTS_PLAN_H

#include "json.h"
#include "pyaccess.h"
#include "text_list.h"
#include "text_set.h"

struct layout_set {
    const struct json_value *members;
    struct text_set strings;
};

struct layout {
    struct layout_set libs;
    struct layout_set binaries;
    struct layout_set tests;
    struct json_value *deps;
    struct layout_set external;
    struct json_value *links;
    struct layout_set apart;
    struct layout_set sourceless;
};

struct test_link {
    struct text dep;
    struct text test;
};

struct test_index {
    struct test_link *links;
    size_t count;
};

struct perf_class {
    struct text target;
    struct text cost_class;
};

struct planned_module {
    struct text label;
    struct text target;
    struct perf_class *perf;
    size_t perf_count;
    struct text_list tests;
    struct text_list deps;
};

struct planned_modules {
    struct planned_module *items;
    size_t count;
};

bool mutants_plan_layout_of(struct pyaccess access, const struct json_value *document, struct layout *layout);
struct text_set mutants_plan_mutated(struct arena *arena, const struct layout *layout, const struct text_set *listed);
struct test_index mutants_plan_test_index(struct arena *arena, const struct layout *layout);
struct text_list mutants_plan_direct_tests(struct arena *arena, const struct test_index *index, struct text module);
struct text_list mutants_plan_own_tests(struct arena *arena, const struct layout *layout, const struct test_index *index, struct text module);
struct text mutants_plan_package(struct text label);

#endif
