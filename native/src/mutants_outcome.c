#include "mutants_verdict.h"

#include "utf8.h"

#include <stdlib.h>

struct placed_record {
    const struct test_record *record;
    size_t position;
};

struct parsed_run {
    struct results_file file;
    struct placed_record *sorted;
    size_t count;
    bool clean;
};

bool outcome_compile(struct arena *arena, struct outcome_patterns *patterns)
{
    return results_compile_test_id(arena, &patterns->test_id) &&
           regex_compile(arena, "[0-9]+ of [0-9]+ checks failed; first: ", &patterns->check_failure);
}

static int compare_placed(const void *left, const void *right)
{
    const struct placed_record *first = left;
    const struct placed_record *second = right;
    int order = text_compare(first->record->test_id, second->record->test_id);
    return order != 0 ? order : (first->position > second->position) - (first->position < second->position);
}

static bool parse_run(struct module_run *run, struct arena *arena, struct text text, struct parsed_run *parsed)
{
    if (!utf8_require_encodable(run->context->arena, text, run->context->failure)) {
        return false;
    }
    parsed->file.name = text_of("results");
    parsed->clean = results_parse_clean(arena, &run->patterns->test_id, text, &parsed->file);
    parsed->count = parsed->file.records.count;
    parsed->sorted = arena_allocate(arena, (parsed->count + 1) * sizeof *parsed->sorted);
    for (size_t i = 0; i < parsed->count; i++) {
        parsed->sorted[i] = (struct placed_record){&parsed->file.records.items[i], i};
    }
    qsort(parsed->sorted, parsed->count, sizeof *parsed->sorted, compare_placed);
    return true;
}

static bool last_of_id(const struct parsed_run *parsed, size_t index)
{
    return index + 1 == parsed->count || !text_equal(parsed->sorted[index].record->test_id, parsed->sorted[index + 1].record->test_id);
}

static bool same_ids(const struct parsed_run *parsed, const struct text_set *ids)
{
    size_t matched = 0;
    for (size_t i = 0; i < parsed->count; i++) {
        if (!last_of_id(parsed, i)) {
            continue;
        }
        if (matched == ids->count || !text_equal(ids->items[matched], parsed->sorted[i].record->test_id)) {
            return false;
        }
        matched++;
    }
    return matched == ids->count;
}

static size_t count_status(const struct parsed_run *parsed, const char *status)
{
    size_t count = 0;
    for (size_t i = 0; i < parsed->count; i++) {
        count += text_is(parsed->sorted[i].record->status, status) ? 1 : 0;
    }
    return count;
}

static bool check_failed(const struct module_run *run, const struct parsed_run *parsed)
{
    bool failed = false;
    for (size_t i = 0; i < parsed->count; i++) {
        const struct test_record *record = parsed->sorted[i].record;
        failed = failed || !text_is(record->status, "pass");
        if (!last_of_id(parsed, i)) {
            continue;
        }
        if (failed && record->reason != NULL && regex_match(&run->patterns->check_failure, record->reason->string)) {
            return true;
        }
        failed = false;
    }
    return false;
}

static struct run_answer judge_parsed(const struct module_run *run, const struct parsed_run *parsed, bool failing)
{
    struct run_answer answer = {OUTCOME_BAD, "unparsable results"};
    if (!parsed->clean || parsed->count == 0) {
        return answer;
    }
    if (count_status(parsed, "skip") > 0) {
        answer.why = "skipped test";
        return answer;
    }
    size_t failed = parsed->count - count_status(parsed, "pass");
    if ((failed > 0) != failing) {
        answer.why = "exit status disagrees with the results";
        return answer;
    }
    answer.why = "";
    answer.outcome = failed == 0 ? OUTCOME_PASS : check_failed(run, parsed) ? OUTCOME_ASSERT : OUTCOME_CRASH;
    return answer;
}

static void compare_baseline(const struct baseline_run *baseline, const struct parsed_run *parsed, struct run_answer *answer)
{
    bool compared = answer->outcome == OUTCOME_PASS || answer->outcome == OUTCOME_ASSERT;
    if (compared && baseline->passed && !same_ids(parsed, &baseline->ids)) {
        answer->outcome = OUTCOME_BAD;
        answer->why = "different tests than the baseline";
    }
}

static bool has_results(const struct json_value *record)
{
    return json_is_truthy(json_get_literal(record, "results"));
}

bool outcome_of_run(struct module_run *run, size_t test, const struct json_value *record, struct run_answer *answer)
{
    const struct json_value *code = json_get_literal(record, "rc");
    bool failing = json_number_equals(code, 1);
    *answer = (struct run_answer){OUTCOME_CRASH, ""};
    if (json_is_truthy(json_get_literal(record, "timed_out")) || !(failing || json_number_equals(code, 0)) || !has_results(record)) {
        return true;
    }
    struct arena scratch;
    struct parsed_run parsed;
    arena_open(&scratch);
    bool read = parse_run(run, &scratch, json_get_literal(record, "results")->string, &parsed);
    if (read) {
        *answer = judge_parsed(run, &parsed, failing);
        compare_baseline(&run->baseline[test], &parsed, answer);
    }
    arena_close(&scratch);
    return read;
}

static bool all_asserted(const struct parsed_run *parsed)
{
    for (size_t i = 0; i < parsed->count; i++) {
        const struct test_record *record = parsed->sorted[i].record;
        if (!text_is(record->status, "pass") || json_number_equals(record->asserts, 0)) {
            return false;
        }
    }
    return parsed->count > 0 && parsed->clean;
}

static bool clean_exit(const struct json_value *record)
{
    return json_number_equals(json_get_literal(record, "rc"), 0) && !json_is_truthy(json_get_literal(record, "timed_out"));
}

static bool baseline_run(struct module_run *run, const struct json_value *record, struct baseline_run *baseline)
{
    struct parsed_run parsed;
    struct arena *arena = run->context->arena;
    baseline->passed = false;
    if (json_get_literal(record, "killed_by") != NULL || !has_results(record)) {
        return true;
    }
    if (!parse_run(run, arena, json_get_literal(record, "results")->string, &parsed)) {
        return false;
    }
    baseline->passed = clean_exit(record) && all_asserted(&parsed);
    struct text *ids = arena_allocate(arena, (parsed.count + 1) * sizeof *ids);
    for (size_t i = 0; i < parsed.count; i++) {
        ids[i] = parsed.sorted[i].record->test_id;
    }
    text_set_build(arena, ids, parsed.count, &baseline->ids);
    return true;
}

bool outcome_baseline(struct module_run *run)
{
    const struct json_value *tests = run->report->tests;
    run->baseline = arena_allocate(run->context->arena, (tests->count + 1) * sizeof *run->baseline);
    for (size_t i = 0; i < tests->count; i++) {
        struct text name = tests->items[i]->string;
        if (!baseline_run(run, json_get(run->report->baseline_runs, name), &run->baseline[i])) {
            return false;
        }
        if (!run->baseline[i].passed) {
            json_put_literal(run->context->arena, module_finding(run, "baseline-red"), "test", json_string(run->context->arena, name));
        }
    }
    return true;
}
