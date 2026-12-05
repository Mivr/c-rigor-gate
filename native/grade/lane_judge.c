#include "lane.h"

#include "directory.h"
#include "files.h"
#include "mutants_gate.h"

#include <stdio.h>

enum { NAME_CAPACITY = 32 };

struct module_output {
    const char *kind;
    const char *directory;
    size_t index;
};

static const struct json_value *made_for(const struct lane *lane, size_t index)
{
    const struct json_value *modules = json_get_literal(lane->grade.answers[STAGE_LATER].document, "modules");
    const struct json_value *made = modules == NULL || modules->kind != JSON_OBJECT ? NULL : json_get(modules, lane->modules.items[index].label);
    return made == NULL || made->kind != JSON_OBJECT ? NULL : made;
}

static void note(struct lane *lane, const char *rule, size_t index)
{
    struct json_value *finding = judge_finding(&lane->planner.context, rule, SEVERITY_ERROR);
    json_put_text(lane->grade.grading->arena, finding, "module", lane->modules.items[index].label);
}

static bool refuse_module(const struct lane *lane, const char *why, size_t index)
{
    return grading_refuse(lane->grade.grading, why, lane->modules.items[index].label);
}

static bool copy_output(const struct lane *lane, const struct module_output *output, bool *is_there)
{
    const struct grading *grading = lane->grade.grading;
    const struct json_value *made = made_for(lane, output->index);
    const struct json_value *where = made == NULL ? NULL : json_get_literal(made, output->kind);
    char name[NAME_CAPACITY];
    struct text data;
    if (where == NULL) {
        return refuse_module(lane, "Buck2 says nothing of ", output->index);
    }
    *is_there = where->kind != JSON_NULL;
    if (!*is_there) {
        return true;
    }
    const char *path = stage_output(grading, &lane->grade.answers[STAGE_LATER], where);
    if (path == NULL) {
        return refuse_module(lane, "not in an output of Buck2: the mutants of ", output->index);
    }
    snprintf(name, sizeof name, "%03zu.json", output->index);
    return file_read(grading->arena, path, &data, grading->failure) &&
           files_create(grading->arena, directory_join(grading->arena, output->directory, text_of(name)), data, grading->failure);
}

static bool take_report(struct lane *lane, const char *directory, size_t index)
{
    const struct module_output output = {"report", directory, index};
    struct arena *arena = lane->grade.grading->arena;
    bool is_there = false;
    if (!copy_output(lane, &output, &is_there)) {
        return false;
    }
    if (is_there) {
        json_append(arena, lane->built, json_integer(arena, (long long)index));
    } else {
        note(lane, "mutants-build-failed", index);
    }
    return true;
}

static bool take_perf(struct lane *lane, const char *directory, size_t index)
{
    const struct module_output output = {"perf", directory, index};
    bool is_there = false;
    if (lane->modules.items[index].perf_count == 0) {
        return true;
    }
    if (!copy_output(lane, &output, &is_there)) {
        return false;
    }
    if (!is_there) {
        note(lane, "perf-build-failed", index);
    }
    return true;
}

static bool take_outputs(struct lane *lane)
{
    const struct grading *grading = lane->grade.grading;
    const char *reports = grading_path(grading, "mutants-reports");
    const char *perf = grading_path(grading, "mutants-perf");
    bool taken = files_make_directory(grading->arena, reports, grading->failure) && files_make_directory(grading->arena, perf, grading->failure);
    lane->built = json_new(grading->arena, JSON_ARRAY);
    for (size_t i = 0; taken && i < lane->modules.count; i++) {
        taken = take_report(lane, reports, i);
    }
    for (size_t i = 0; taken && i < lane->modules.count; i++) {
        taken = take_perf(lane, perf, i);
    }
    planner_give(&lane->planner, "reports", reports);
    planner_give(&lane->planner, "perf_results", perf);
    planner_give(&lane->planner, "approvals", grading_path(grading, "approvals.resolved.json"));
    return taken;
}

static bool judge_reports(struct lane *lane)
{
    const struct grading *grading = lane->grade.grading;
    struct planner *planner = &lane->planner;
    const struct gate_inputs inputs = {lane->plan, lane->built, &lane->modules, NULL, false};
    struct gate_answer answer;
    if (!mutants_judge_modules(&planner->context, &inputs, &answer)) {
        return failure_raise(grading->failure, planner->problem.kind, planner->problem.message);
    }
    for (size_t i = 0; i < answer.findings->count; i++) {
        json_append(grading->arena, planner->result.findings, answer.findings->items[i]);
    }
    return true;
}

bool lane_judge(struct lane *lane)
{
    planner_open(lane->grade.grading, "mutants", &lane->planner);
    return take_outputs(lane) && (lane->built->count == 0 || judge_reports(lane));
}
