#include "fuzz.h"

#include "applicability.h"
#include "applicability_table.h"
#include "buffer.h"
#include "grade_policy.h"
#include "pyrepr.h"
#include "results_dir.h"

#include <stdlib.h>
#include <string.h>

bool fuzz_fail(struct judge_context *context, struct text where, const char *why)
{
    return results_fail(context, "fuzz", where, why);
}

const char *fuzz_why(struct arena *arena, const char *before, struct text label, const char *after)
{
    struct buffer why;
    buffer_start(&why, arena);
    buffer_add_string(&why, before);
    buffer_add_text(&why, label);
    buffer_add_string(&why, after);
    buffer_add_byte(&why, '\0');
    return why.bytes;
}

static bool fail_module(struct fuzz_run *run, struct text label, const char *after)
{
    return fuzz_fail(run->context, text_of("policy"), fuzz_why(run->context->arena, "module ", label, after));
}

static int compare_modules(const void *left, const void *right)
{
    return text_compare(((const struct fuzz_module *)left)->label, ((const struct fuzz_module *)right)->label);
}

const struct fuzz_module *fuzz_module_find(const struct fuzz_required *required, struct text label)
{
    struct fuzz_module key;
    memset(&key, 0, sizeof key);
    key.label = label;
    return required->count == 0 ? NULL : bsearch(&key, required->items, required->count, sizeof key, compare_modules);
}

static bool runs_valid(const struct json_value *runs)
{
    return runs->kind == JSON_INTEGER && runs->digits.length == 0 && runs->integer >= 1 && runs->integer <= FUZZ_MAX_RUNS;
}

static bool check_table(struct fuzz_run *run, struct text label, const struct json_value *table)
{
    const struct json_value *fuzz = json_get_literal(table, "fuzz");
    const struct json_value *runs = json_get_literal(table, "fuzz_runs");
    if (fuzz != NULL && fuzz->kind != JSON_TRUE && fuzz->kind != JSON_FALSE) {
        return fail_module(run, label, ": fuzz must be true or false");
    }
    if (runs != NULL && !runs_valid(runs)) {
        return fail_module(run, label, ": fuzz_runs must be an integer in [1, 2000000]");
    }
    return true;
}

static bool declares_parser(struct fuzz_run *run, struct text label, const struct json_value *table, bool *parser)
{
    struct applicability_row row;
    if (!applicability_declared(run->context, label, table, &row)) {
        return false;
    }
    *parser = false;
    for (size_t i = 0; i < row.declared_count; i++) {
        *parser = *parser || text_is(row.declared[i], "parser");
    }
    return true;
}

static bool must_fuzz(struct fuzz_run *run, struct text label, const struct json_value *table, bool *must)
{
    const struct json_value *fuzz = json_get_literal(table, "fuzz");
    *must = fuzz != NULL && fuzz->kind == JSON_TRUE;
    if (!*must && !declares_parser(run, label, table, must)) {
        return false;
    }
    *must = *must || text_set_has(&run->from_facts, label);
    return true;
}

static bool odd_label(struct fuzz_run *run, struct text label)
{
    struct buffer odd;
    buffer_start(&odd, run->context->arena);
    pyrepr_text(&odd, label);
    return fuzz_fail(run->context, text_of("policy"), fuzz_why(run->context->arena, "odd module label ", buffer_text(&odd), ""));
}

static void require(struct fuzz_run *run, struct text label, long long runs)
{
    struct fuzz_module *module = &run->required.items[run->required.count++];
    memset(module, 0, sizeof *module);
    module->label = label;
    module->runs = runs;
}

static bool add_module(struct fuzz_run *run, struct text label, const struct json_value *table)
{
    bool must = false;
    if (table->kind != JSON_OBJECT) {
        return fail_module(run, label, " must be a table");
    }
    if (!check_table(run, label, table) || !must_fuzz(run, label, table, &must)) {
        return false;
    }
    const struct json_value *runs = json_get_literal(table, "fuzz_runs");
    if (runs != NULL && !must) {
        return fail_module(run, label, ": fuzz_runs without fuzz = true or the parser profile");
    }
    if (must && !regex_fullmatch(&run->patterns.label, label)) {
        return odd_label(run, label);
    }
    if (must) {
        require(run, label, runs == NULL ? FUZZ_DEFAULT_RUNS : runs->integer);
    }
    return true;
}

static void add_from_facts(struct fuzz_run *run, size_t declared)
{
    qsort(run->required.items, declared, sizeof *run->required.items, compare_modules);
    struct fuzz_required listed = {run->required.items, declared};
    for (size_t i = 0; i < run->from_facts.count; i++) {
        if (fuzz_module_find(&listed, run->from_facts.items[i]) == NULL) {
            require(run, run->from_facts.items[i], FUZZ_DEFAULT_RUNS);
        }
    }
    qsort(run->required.items, run->required.count, sizeof *run->required.items, compare_modules);
}

static bool policy_modules(struct fuzz_run *run, const char *path, size_t extra_frames, const struct json_value **modules)
{
    struct json_value *document = NULL;
    run->from_facts.count = 0;
    if (run->table != NULL) {
        run->from_facts = applicability_with_technique(run->context->arena, run->table, "fuzz");
    }
    if (!grade_policy_load(run->context, (struct grade_policy_source){path, extra_frames}, &document)) {
        return false;
    }
    *modules = json_get_literal(document, "module");
    if (*modules != NULL && (*modules)->kind != JSON_OBJECT) {
        return fuzz_fail(run->context, text_of("policy"), "[module] must be a table of tables");
    }
    return true;
}

bool fuzz_load_policy(struct fuzz_run *run, const char *path, size_t extra_frames)
{
    const struct json_value *modules = NULL;
    if (!policy_modules(run, path, extra_frames, &modules)) {
        return false;
    }
    size_t count = modules == NULL ? 0 : modules->count;
    run->required.items = arena_allocate(run->context->arena, (count + run->from_facts.count + 1) * sizeof *run->required.items);
    run->required.count = 0;
    for (size_t i = 0; i < count; i++) {
        if (!add_module(run, modules->members[i].key, modules->members[i].value)) {
            return false;
        }
    }
    add_from_facts(run, run->required.count);
    return true;
}

bool fuzz_load_regressions(struct fuzz_run *run, const char *path)
{
    static const struct regression_rules rules = {"fuzz", "[0-9a-f]{64}", "must be an object of target label -> list of sha256",
                                                  " (a label and a list of distinct lowercase sha256)"};
    return regressions_load(run->context, path, &rules, &run->regressions);
}
