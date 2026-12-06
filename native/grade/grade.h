#ifndef RIGOR_GRADE_H
#define RIGOR_GRADE_H

#include "assemble.h"
#include "mutants_plan.h"
#include "sim_settings.h"
#include "stage.h"
#include "untouched.h"

enum grade_stage { STAGE_FIRST, STAGE_MODES, STAGE_LATER, STAGE_WITNESS, STAGE_COUNT };
enum early_gate { EARLY_CLONE, EARLY_ASSEMBLE, EARLY_TOOLCHAIN, EARLY_COUNT };

struct grade_problem {
    const char *gate;
    struct failure failure;
};

struct witness_choice {
    struct assembled_tree tree;
    struct text_set judged;
    struct text_set same;
    bool is_assembled;
    bool equals_head;
    const char *tests_plan;
    const char *mutants_plan;
    struct text package;
};

struct grade {
    struct grading *grading;
    struct assembled_tree head;
    struct gate_result early[EARLY_COUNT];
    bool is_early_done[EARLY_COUNT];
    struct grade_problem problem;
    struct grade_problem witness_problem;
    struct sim_settings sim;
    struct stage_answer answers[STAGE_COUNT];
    struct json_value *layout;
    struct witness_choice witness;
    struct text mutants_package;
    size_t mutant_modules;
    bool is_loaded;
    bool has_perf_targets;
    bool has_table;
    bool is_modes_done;
    bool is_later_done;
    bool is_stopped;
    struct untouched_files *files[2];
    struct text_set selected;
};

bool grade_keep_problem(const struct grade *grade, const char *gate, struct grade_problem *problem);
bool grade_raise(const struct grade *grade, const struct grade_problem *problem);
bool grade_wants(const struct grade *grade, const char *gate);
bool grade_all_passed(const struct grade *grade, const char *const *gates, size_t count);
bool grade_needs_build(const struct grade *grade);
void grade_put_selection(const struct grade *grade, struct json_value *plan);

#endif
