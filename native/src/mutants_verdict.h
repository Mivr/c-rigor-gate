#ifndef RIGOR_MUTANTS_VERDICT_H
#define RIGOR_MUTANTS_VERDICT_H

#include "mutants_report.h"
#include "results.h"

enum verdict_kind {
    VERDICT_KILLED_ASSERT,
    VERDICT_KILLED_CRASH,
    VERDICT_KILLED_PERF,
    VERDICT_SURVIVED,
    VERDICT_EQUIVALENT,
    VERDICT_DUPLICATE,
    VERDICT_UNVIABLE,
    VERDICT_UNRUN,
    VERDICT_COUNT
};

struct mutant_verdict {
    enum verdict_kind kind;
    const struct mutant *original;
};

struct outcome_patterns {
    struct regex test_id;
    struct regex check_failure;
};

struct baseline_run {
    bool passed;
    struct text_set ids;
};

struct mutated_function {
    size_t source;
    struct text name;
};

struct mutated_functions {
    struct mutated_function *items;
    size_t count;
    size_t *of_mutant;
    struct text_set *by_source;
};

struct module_run {
    struct judge_context *context;
    const struct mutant_report *report;
    const struct outcome_patterns *patterns;
    struct mutated_functions functions;
    struct baseline_run *baseline;
    struct mutant_verdict *verdicts;
};

enum run_outcome { OUTCOME_PASS, OUTCOME_ASSERT, OUTCOME_CRASH, OUTCOME_BAD };

struct run_answer {
    enum run_outcome outcome;
    const char *why;
};

const char *mutant_verdict_name(enum verdict_kind kind);
bool outcome_compile(struct arena *arena, struct outcome_patterns *patterns);
bool outcome_of_run(struct module_run *run, size_t test, const struct json_value *record, struct run_answer *answer);
bool outcome_baseline(struct module_run *run);
struct text mutant_place(struct arena *arena, const struct mutant *mutant);
struct json_value *module_finding(struct module_run *run, const char *rule);
struct json_value *module_file_finding(struct module_run *run, const char *rule, struct text file);
void module_functions(struct module_run *run);
void module_accounting(struct module_run *run);
bool module_derive(struct module_run *run);

#endif
