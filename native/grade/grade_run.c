#define _POSIX_C_SOURCE 200809L

#include "grade_run.h"

#include "baselines_apply.h"
#include "catalog_package.h"
#include "clone_gate.h"
#include "file_io.h"
#include "inputs.h"
#include "later.h"
#include "product_files.h"
#include "toolchain.h"
#include "turns.h"
#include "verdict.h"
#include "witness_files.h"

#include <stdio.h>
#include <time.h>

enum { NANOSECONDS = 1000000000, TENTH = 100000000, NAME_WIDTH = 14 };

bool grade_run_set_apart(struct grade *grade)
{
    const struct grading *grading = grade->grading;
    const struct json_value *tests = json_get_literal(grade->layout, "tests");
    struct decoupling_config *config = arena_allocate(grading->arena, sizeof *config);
    struct json_value *apart = json_new(grading->arena, JSON_ARRAY);
    if (tests == NULL || !json_is_string_list(tests)) {
        return grading_refuse(grading, "Buck2 answered with an odd layout", text_of(""));
    }
    bool is_known = product_files_decoupling(grading, config);
    for (size_t i = 0; is_known && i < tests->count; i++) {
        struct text label = tests->items[i]->string;
        if (decoupling_is_in(config, DECOUPLING_INTEGRATION, label) || decoupling_is_in(config, DECOUPLING_SIMULATION, label)) {
            json_append(grading->arena, apart, tests->items[i]);
        }
    }
    json_set_literal(grading->arena, grade->layout, "apart", apart);
    return true;
}

static bool read_product(struct grade *grade)
{
    const struct json_value *answer = grade->answers[STAGE_FIRST].document;
    const struct json_value *broken = json_get_literal(answer, "broken");
    struct json_value *layout = json_get_literal(answer, "layout");
    if (broken == NULL || broken->kind != JSON_OBJECT) {
        return grading_refuse(grade->grading, "Buck2 does not say what of the product does not load", text_of(""));
    }
    grade->layout = layout != NULL && layout->kind == JSON_OBJECT ? layout : NULL;
    grade->is_loaded = broken->count == 0 && grade->layout != NULL;
    return grade->layout == NULL || grade_run_set_apart(grade);
}

static bool run_first(struct grade *grade)
{
    const struct grading *grading = grade->grading;
    struct json_value *plan = json_new(grading->arena, JSON_OBJECT);
    bool is_buildable = result_passes(&grade->early[EARLY_ASSEMBLE]) && grade->is_early_done[EARLY_TOOLCHAIN] &&
                        result_passes(&grade->early[EARLY_TOOLCHAIN]) && grade_needs_build(grade);
    sim_settings_read(grading, &grade->sim);
    json_put_literal(grading->arena, plan, "build", json_boolean(grading->arena, is_buildable));
    grade_put_selection(grade, plan);
    const struct stage stage = {"first", "tree", plan, grade->sim.words, grade->sim.count};
    bool written = inputs_write(grading, &grade->head) && later_write_perf(grade) && catalog_package_write(grading);
    if (!written || !stage_run(grading, &stage, &grade->answers[STAGE_FIRST])) {
        return false;
    }
    return read_product(grade);
}

static bool run_toolchain(struct grade *grade)
{
    bool is_due = !grade->grading->options.uncached || result_passes(&grade->early[EARLY_ASSEMBLE]);
    grade->is_early_done[EARLY_TOOLCHAIN] = is_due && toolchain_gate_run(grade->grading, &grade->early[EARLY_TOOLCHAIN]);
    return !is_due || grade->is_early_done[EARLY_TOOLCHAIN];
}

static bool run_assemble(struct grade *grade)
{
    grade->is_early_done[EARLY_ASSEMBLE] = assemble_gate_run(grade->grading, &grade->head, &grade->early[EARLY_ASSEMBLE]) &&
                                           untouched_record(grade->grading, &grade->head, &grade->files[0]);
    return grade->is_early_done[EARLY_ASSEMBLE];
}

void grade_run_prepare(struct grade *grade)
{
    grade->is_early_done[EARLY_CLONE] = clone_gate_run(grade->grading, &grade->early[EARLY_CLONE]);
    if (!grade->is_early_done[EARLY_CLONE]) {
        grade_keep_problem(grade, "clone", &grade->problem);
    } else if (!witness_files_read_role(grade->grading) || (grade_wants(grade, "contract") && !witness_files_check(grade->grading))) {
        grade_keep_problem(grade, "contract", &grade->problem);
    } else if (!run_assemble(grade)) {
        grade_keep_problem(grade, "assemble", &grade->problem);
    } else if (!run_toolchain(grade)) {
        grade_keep_problem(grade, "toolchain", &grade->problem);
    } else if (!run_first(grade)) {
        grade_keep_problem(grade, turns_any_staged_gate, &grade->problem);
    }
}

static double tenths_since(const struct timespec *started)
{
    struct timespec now;
    clock_gettime(CLOCK_MONOTONIC, &now);
    long long passed = (long long)(now.tv_sec - started->tv_sec) * NANOSECONDS + (now.tv_nsec - started->tv_nsec);
    return (double)((passed + TENTH / 2) / TENTH) / 10;
}

static bool write_result(const struct grade *grade, struct gate_result *result, double seconds)
{
    const struct grading *grading = grade->grading;
    struct text bytes;
    struct text name = buffer_wrapped(grading->arena, "results/", result->gate, ".json");
    json_set_literal(grading->arena, result->metadata, "seconds", json_float(grading->arena, seconds));
    return result_bytes(grading->arena, result, &bytes, grading->failure) &&
           file_write_atomic(grading->arena, grading_path(grading, name.bytes), bytes, grading->failure);
}

static bool print_turn(const struct grade *grade, struct text gate, const char *status)
{
    struct buffer line;
    buffer_start(&line, grade->grading->arena);
    buffer_add_padded(&line, gate, NAME_WIDTH);
    buffer_add_byte(&line, ' ');
    buffer_add_string(&line, status);
    return command_print(grade->grading->command, &line);
}

static bool apply_baselines(const struct grade *grade, struct gate_result *result)
{
    const struct grading *grading = grade->grading;
    const struct baseline_grade baseline = {grading->sources.baselines, grading->sources.approvals,
                                            grading_path(grading, "approvals.resolved.json"), grading->product.name, grading->head};
    return baselines_apply(&grading->command->context, &baseline, result);
}

static bool stop_at(struct grade *grade, struct text gate, double seconds)
{
    struct gate_result result;
    grade->is_stopped = true;
    grade_keep_problem(grade, "", &grade->problem);
    result_start(grade->grading->arena, &result, gate);
    result_internal_error(grade->grading->arena, &result, &grade->problem.failure);
    return write_result(grade, &result, seconds) && print_turn(grade, gate, "FAIL (internal error)");
}

static bool take_turn(struct grade *grade, struct text gate)
{
    struct grading *grading = grade->grading;
    const char *name = arena_copy(grading->arena, gate.bytes, gate.length);
    struct gate_result result;
    struct timespec started;
    bool was_run = false;
    clock_gettime(CLOCK_MONOTONIC, &started);
    if (!turns_take(grade, name, &was_run, &result) || (was_run && !apply_baselines(grade, &result))) {
        return stop_at(grade, gate, tenths_since(&started));
    }
    if (!was_run) {
        return print_turn(grade, gate, "NOT_RUN");
    }
    bool passes = result_passes(&result);
    grading_record(grading, name, passes ? GATE_PASS : GATE_FAIL);
    return write_result(grade, &result, tenths_since(&started)) && print_turn(grade, gate, passes ? "PASS" : "FAIL");
}

bool grade_run_gates(struct grade *grade)
{
    struct pyaccess access = {grade->grading->arena, grade->grading->failure};
    struct gate_order order;
    bool good = verdict_parse_order(access, grade->grading->order, &order);
    for (size_t i = 0; good && !grade->is_stopped && i < order.count; i++) {
        good = take_turn(grade, order.items[i]);
    }
    return good;
}
