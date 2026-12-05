#include "lane.h"

#include "cli.h"
#include "mutants_verdict.h"
#include "pyrepr.h"

#include <stdlib.h>
#include <string.h>

enum { VERDICT_WIDTH = 14, LABEL_WIDTH = 12 };

struct lane_table {
    const struct grading *grading;
    struct planner planner;
    struct mutant_reports reports;
    struct outcome_patterns patterns;
};

static void add_field(struct buffer *line, const struct mutant *mutant, const char *key, const char *after)
{
    pystr_value(line, json_get_literal(mutant->document, key));
    buffer_add_string(line, after);
}

static bool print_mutant(const struct lane_table *table, const struct module_run *run, size_t index, struct text label)
{
    const struct mutant *mutant = &run->report->mutants[index];
    struct buffer line;
    buffer_start(&line, table->grading->arena);
    buffer_add_padded(&line, text_of(mutant_verdict_name(run->verdicts[index].kind)), VERDICT_WIDTH);
    buffer_add_byte(&line, ' ');
    buffer_add_padded(&line, label, LABEL_WIDTH);
    buffer_add_byte(&line, ' ');
    add_field(&line, mutant, "file", ":");
    add_field(&line, mutant, "line", "  ");
    add_field(&line, mutant, "id", "  ");
    add_field(&line, mutant, "function", ": ");
    add_field(&line, mutant, "original", " -> ");
    add_field(&line, mutant, "replacement", "");
    return command_print(table->grading->command, &line);
}

static struct json_value *count_verdicts(struct arena *arena, const struct module_run *run)
{
    struct json_value *counts = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < run->report->mutant_count; i++) {
        const char *name = mutant_verdict_name(run->verdicts[i].kind);
        const struct json_value *before = json_get_literal(counts, name);
        json_set_literal(arena, counts, name, json_integer(arena, before == NULL ? 1 : before->integer + 1));
    }
    return counts;
}

static bool print_counts(const struct lane_table *table, const struct module_run *run, struct text label)
{
    struct arena *arena = table->grading->arena;
    const struct json_value *counts = count_verdicts(arena, run);
    struct buffer line;
    buffer_start(&line, arena);
    const struct json_member *sorted = json_sorted_members(arena, counts);
    buffer_add_text(&line, label);
    buffer_add_string(&line, ": ");
    buffer_add_unsigned(&line, run->report->mutant_count);
    buffer_add_string(&line, " mutants, ");
    for (size_t i = 0; i < counts->count; i++) {
        buffer_add_string(&line, i > 0 ? ", " : "");
        buffer_add_signed(&line, sorted[i].value->integer);
        buffer_add_byte(&line, ' ');
        buffer_add_text(&line, sorted[i].key);
    }
    buffer_add_string(&line, counts->count == 0 ? "none" : "");
    return command_print(table->grading->command, &line);
}

static bool print_report(struct lane_table *table, const struct mutant_report *report, struct text label)
{
    struct module_run run;
    memset(&run, 0, sizeof run);
    run.context = &table->planner.context;
    run.report = report;
    run.patterns = &table->patterns;
    module_functions(&run);
    if (!outcome_baseline(&run) || !module_derive(&run)) {
        return failure_raise(table->grading->failure, table->planner.problem.kind, table->planner.problem.message);
    }
    for (size_t i = 0; i < report->mutant_count; i++) {
        if (!print_mutant(table, &run, i, label)) {
            return false;
        }
    }
    return print_counts(table, &run, label);
}

static bool print_module(struct lane_table *table, const struct planned_module *module)
{
    for (size_t i = 0; i < table->reports.count; i++) {
        if (text_equal(table->reports.items[i].label, module->target)) {
            return print_report(table, &table->reports.items[i], module->label);
        }
    }
    return true;
}

static int compare_labels(const void *left, const void *right)
{
    return text_compare(((const struct planned_module *)left)->label, ((const struct planned_module *)right)->label);
}

static bool print_table(const struct lane *lane)
{
    const struct grading *grading = lane->grade.grading;
    struct lane_table *table = arena_allocate(grading->arena, sizeof *table);
    struct planned_module *sorted = arena_allocate(grading->arena, (lane->modules.count + 1) * sizeof *sorted);
    memset(table, 0, sizeof *table);
    memcpy(sorted, lane->modules.items, lane->modules.count * sizeof *sorted);
    qsort(sorted, lane->modules.count, sizeof *sorted, compare_labels);
    table->grading = grading;
    planner_open(grading, "mutants", &table->planner);
    if (!mutants_load_reports(&table->planner.context, grading_path(grading, "mutants-reports"), &table->reports)) {
        return failure_raise(grading->failure, table->planner.problem.kind, table->planner.problem.message);
    }
    bool printed = outcome_compile(grading->arena, &table->patterns);
    for (size_t i = 0; printed && i < lane->modules.count; i++) {
        printed = print_module(table, &sorted[i]);
    }
    return printed;
}

static bool print_finding(const struct grading *grading, const struct json_value *finding)
{
    const struct json_member *members = json_sorted_members(grading->arena, finding);
    struct json_value *sorted = json_new(grading->arena, JSON_OBJECT);
    struct buffer line;
    if (json_is_string(json_get_literal(finding, "severity"), "info")) {
        return true;
    }
    for (size_t i = 0; i < finding->count; i++) {
        json_put(grading->arena, sorted, members[i].key, members[i].value);
    }
    buffer_start(&line, grading->arena);
    buffer_add_string(&line, "finding ");
    pyrepr_value(&line, sorted);
    return command_print(grading->command, &line);
}

static bool print_errors(const struct lane *lane)
{
    const struct grading *grading = lane->grade.grading;
    const struct json_value *errors = json_get_literal(lane->grade.answers[STAGE_LATER].document, "errors");
    bool printed = true;
    for (size_t i = 0; printed && errors != NULL && errors->kind == JSON_ARRAY && i < errors->count; i++) {
        struct buffer line;
        buffer_start(&line, grading->arena);
        buffer_add_string(&line, "not built: ");
        pystr_value(&line, errors->items[i]);
        printed = command_print(grading->command, &line);
    }
    return printed;
}

static bool print_actions(const struct lane *lane)
{
    const struct event_summary *events = &lane->grade.answers[STAGE_LATER].events;
    struct buffer line;
    buffer_start(&line, lane->grade.grading->arena);
    buffer_add_string(&line, "mutant actions: ");
    buffer_add_unsigned(&line, events->executed);
    buffer_add_string(&line, " executed, ");
    buffer_add_unsigned(&line, events->cached);
    buffer_add_string(&line, " from the cache; modules built ");
    buffer_add_unsigned(&line, lane->built->count);
    buffer_add_string(&line, " of ");
    buffer_add_unsigned(&line, lane->modules.count);
    return command_print(lane->grade.grading->command, &line);
}

static bool print_verdict(const struct lane *lane, bool passes)
{
    struct buffer line;
    buffer_start(&line, lane->grade.grading->arena);
    buffer_add_string(&line, "verdict of ");
    for (size_t i = 0; i < lane->modules.count; i++) {
        buffer_add_string(&line, i > 0 ? ", " : "");
        buffer_add_text(&line, lane->modules.items[i].label);
    }
    buffer_add_string(&line, passes ? ": PASS" : ": FAIL");
    return command_print(lane->grade.grading->command, &line);
}

bool lane_report(const struct lane *lane, int *exit_code)
{
    const struct json_value *findings = lane->planner.result.findings;
    bool passes = result_passes(&lane->planner.result) && lane->built->count == lane->modules.count;
    bool printed = (lane->built->count == 0 || print_table(lane)) && print_errors(lane);
    for (size_t i = 0; printed && i < findings->count; i++) {
        printed = print_finding(lane->grade.grading, findings->items[i]);
    }
    *exit_code = passes ? EXIT_PASS : EXIT_FAIL;
    return printed && print_actions(lane) && print_verdict(lane, passes);
}
