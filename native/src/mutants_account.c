#include "mutants_verdict.h"

#include <stdlib.h>
#include <string.h>

struct placed_function {
    struct mutated_function function;
    size_t mutant;
};

static int compare_placed(const void *left, const void *right)
{
    const struct mutated_function *first = &((const struct placed_function *)left)->function;
    const struct mutated_function *second = &((const struct placed_function *)right)->function;
    if (first->source != second->source) {
        return first->source < second->source ? -1 : 1;
    }
    return text_compare(first->name, second->name);
}

static struct placed_function *placed_functions(struct arena *arena, const struct mutant_report *report)
{
    struct placed_function *placed = arena_allocate(arena, (report->mutant_count + 1) * sizeof *placed);
    for (size_t i = 0; i < report->mutant_count; i++) {
        placed[i].function.source = report->mutants[i].source;
        placed[i].function.name = report->mutants[i].function;
        placed[i].mutant = i;
    }
    qsort(placed, report->mutant_count, sizeof *placed, compare_placed);
    return placed;
}

static void split_by_source(struct arena *arena, struct mutated_functions *functions, size_t sources)
{
    struct text *names = arena_allocate(arena, (functions->count + 1) * sizeof *names);
    functions->by_source = arena_allocate(arena, (sources + 1) * sizeof *functions->by_source);
    memset(functions->by_source, 0, (sources + 1) * sizeof *functions->by_source);
    for (size_t i = 0; i < functions->count; i++) {
        struct text_set *set = &functions->by_source[functions->items[i].source];
        names[i] = functions->items[i].name;
        set->items = set->count == 0 ? &names[i] : set->items;
        set->count++;
    }
}

void module_functions(struct module_run *run)
{
    struct arena *arena = run->context->arena;
    const struct mutant_report *report = run->report;
    const struct placed_function *placed = placed_functions(arena, report);
    struct mutated_functions *functions = &run->functions;
    functions->items = arena_allocate(arena, (report->mutant_count + 1) * sizeof *functions->items);
    functions->of_mutant = arena_allocate(arena, (report->mutant_count + 1) * sizeof *functions->of_mutant);
    functions->count = 0;
    for (size_t i = 0; i < report->mutant_count; i++) {
        if (i == 0 || compare_placed(&placed[i - 1], &placed[i]) != 0) {
            functions->items[functions->count++] = placed[i].function;
        }
        functions->of_mutant[placed[i].mutant] = functions->count - 1;
    }
    split_by_source(arena, functions, report->source_count);
}

struct accounting {
    struct module_run *run;
    const struct mutant_source *source;
    const struct text_set *mutated;
    struct text_set functions;
    struct json_value *problems;
};

static struct text_set names_of(struct arena *arena, const struct json_value *entries, const char *key)
{
    struct text *names = arena_allocate(arena, (entries->count + 1) * sizeof *names);
    for (size_t i = 0; i < entries->count; i++) {
        names[i] = json_get_literal(entries->items[i], key)->string;
    }
    struct text_set set;
    text_set_build(arena, names, entries->count, &set);
    return set;
}

static void add_problem(struct accounting *accounting, const char *what, struct text_set names)
{
    struct arena *arena = accounting->run->context->arena;
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < names.count; i++) {
        json_append(arena, list, json_string(arena, names.items[i]));
    }
    if (names.count > 0) {
        json_put_literal(arena, accounting->problems, what, list);
    }
}

static void count_problems(struct accounting *accounting, size_t listed, bool distinct)
{
    struct arena *arena = accounting->run->context->arena;
    struct text_set skipped = names_of(arena, accounting->source->skipped, "name");
    if (!json_number_equals(accounting->source->definitions, (long long)listed)) {
        json_put_literal(arena, accounting->problems, "listed", json_integer(arena, (long long)listed));
    }
    if (!distinct || text_set_meet(arena, &accounting->functions, &skipped).count > 0) {
        json_put_literal(arena, accounting->problems, "duplicates", json_boolean(arena, true));
    }
}

static void name_problems(struct accounting *accounting)
{
    struct arena *arena = accounting->run->context->arena;
    struct text_set hidden = names_of(arena, accounting->source->hidden, "function");
    struct text_set unmutated;
    text_set_build(arena, accounting->source->unmutated, accounting->source->unmutated_count, &unmutated);
    struct text_set quiet = text_set_minus(arena, &accounting->functions, accounting->mutated);
    add_problem(accounting, "no mutant and no reason", text_set_minus(arena, &quiet, &unmutated));
    add_problem(accounting, "mutants of unlisted functions", text_set_minus(arena, accounting->mutated, &accounting->functions));
    add_problem(accounting, "reason given although mutated", text_set_meet(arena, &unmutated, accounting->mutated));
    add_problem(accounting, "macro-hidden code in unlisted functions", text_set_minus(arena, &hidden, &accounting->functions));
}

static size_t last_index(const struct json_value *places, const struct mutant_source *source)
{
    return (size_t)json_get(places, source->file)->integer;
}

static void account_source(struct accounting *accounting)
{
    struct arena *arena = accounting->run->context->arena;
    const struct mutant_source *source = accounting->source;
    size_t listed = source->function_count + source->skipped->count;
    bool distinct = text_set_build(arena, source->functions, source->function_count, &accounting->functions);
    accounting->problems = json_new(arena, JSON_OBJECT);
    count_problems(accounting, listed, distinct);
    name_problems(accounting);
    if (accounting->problems->count > 0) {
        struct json_value *finding = module_file_finding(accounting->run, "unaccounted-function", source->file);
        json_put_literal(arena, finding, "definitions", (struct json_value *)(size_t)source->definitions);
        json_put_literal(arena, finding, "listed", json_integer(arena, (long long)listed));
        json_put_literal(arena, finding, "problems", accounting->problems);
    }
    for (size_t i = 0; i < source->unmutated_count; i++) {
        if (!text_set_has(accounting->mutated, source->unmutated[i])) {
            struct json_value *finding = module_file_finding(accounting->run, "no-mutable-token", source->file);
            json_put_literal(arena, finding, "function", json_string(arena, source->unmutated[i]));
        }
    }
}

void module_accounting(struct module_run *run)
{
    const struct mutant_report *report = run->report;
    struct accounting accounting = {run, NULL, NULL, {NULL, 0}, NULL};
    for (size_t i = 0; i < report->source_count; i++) {
        accounting.source = &report->sources[i];
        accounting.mutated = &run->functions.by_source[last_index(report->places, accounting.source)];
        account_source(&accounting);
    }
    for (size_t i = 0; i < report->source_count; i++) {
        const struct mutant_source *source = &report->sources[i];
        if (!source->baseline.compiled || !text_equal(source->baseline.hash, source->original.hash)) {
            module_file_finding(run, "harness-mismatch", source->file);
        }
    }
}
