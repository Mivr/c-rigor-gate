#include "mutants_verdict.h"

#include "buffer.h"

#include <string.h>

struct derive_state {
    struct module_run *run;
    struct json_value *seen;
    struct json_value *same;
    struct json_value *positions;
    bool *asserted;
};

struct json_value *module_finding(struct module_run *run, const char *rule)
{
    struct json_value *finding = judge_finding(run->context, rule, SEVERITY_ERROR);
    json_put_literal(run->context->arena, finding, "module", json_string(run->context->arena, run->report->label));
    return finding;
}

struct json_value *module_file_finding(struct module_run *run, const char *rule, struct text file)
{
    struct json_value *finding = module_finding(run, rule);
    json_put_literal(run->context->arena, finding, "file", json_string(run->context->arena, file));
    return finding;
}

static struct text object_key(struct arena *arena, struct text object, struct text low, struct text file)
{
    struct buffer key;
    buffer_start(&key, arena);
    buffer_add_text(&key, object);
    buffer_add_text(&key, low);
    buffer_add_text(&key, file);
    return buffer_text(&key);
}

static struct json_value *mutant_finding(struct module_run *run, const char *rule, const struct mutant *mutant, const char *reason)
{
    struct arena *arena = run->context->arena;
    struct json_value *finding = module_finding(run, rule);
    json_put_literal(arena, finding, "id", json_string(arena, mutant->ident));
    if (reason != NULL) {
        json_put_literal(arena, finding, "reason", json_literal(arena, reason));
    }
    return finding;
}

static struct json_value *test_finding(struct module_run *run, const char *rule, const struct mutant *mutant, size_t test)
{
    struct json_value *finding = mutant_finding(run, rule, mutant, NULL);
    json_put_literal(run->context->arena, finding, "test", run->report->tests->items[test]);
    return finding;
}

static bool skipped_rightly(const struct derive_state *state, const struct json_value *killer, size_t test)
{
    const struct json_value *position = json_get(state->positions, killer->string);
    return position != NULL && (size_t)position->integer < test && state->asserted[position->integer];
}

static bool skipped_run(struct derive_state *state, const struct mutant *mutant, size_t test, struct json_value *killer)
{
    if (skipped_rightly(state, killer, test)) {
        return true;
    }
    json_put_literal(state->run->context->arena, test_finding(state->run, "bad-skip", mutant, test), "killed_by", killer);
    return false;
}

struct mutant_kinds {
    bool unrun;
    bool asserted;
    bool crashed;
};

static bool executed_run(struct derive_state *state, const struct mutant *mutant, size_t test, struct mutant_kinds *kinds)
{
    struct arena *arena = state->run->context->arena;
    const struct json_value *record = json_get(mutant->runs, state->run->report->tests->items[test]->string);
    struct run_answer answer;
    if (!outcome_of_run(state->run, test, record, &answer)) {
        return false;
    }
    if (answer.outcome == OUTCOME_BAD) {
        kinds->unrun = true;
        json_put_literal(arena, test_finding(state->run, "bad-results", mutant, test), "reason", json_literal(arena, answer.why));
    }
    state->asserted[test] = answer.outcome == OUTCOME_ASSERT;
    kinds->asserted = kinds->asserted || answer.outcome == OUTCOME_ASSERT;
    kinds->crashed = kinds->crashed || answer.outcome == OUTCOME_CRASH;
    return true;
}

static bool judge_run(struct derive_state *state, const struct mutant *mutant, size_t test, struct mutant_kinds *kinds)
{
    const struct json_value *record = json_get(mutant->runs, state->run->report->tests->items[test]->string);
    struct json_value *killer = json_get_literal(record, "killed_by");
    if (record == NULL) {
        kinds->unrun = true;
        test_finding(state->run, "missing-run", mutant, test);
        return true;
    }
    if (killer != NULL) {
        kinds->unrun = !skipped_run(state, mutant, test, killer) || kinds->unrun;
        return true;
    }
    return executed_run(state, mutant, test, kinds);
}

static bool live_verdict(struct derive_state *state, const struct mutant *mutant, struct mutant_verdict *verdict)
{
    size_t tests = state->run->report->tests->count;
    struct mutant_kinds kinds = {false, false, false};
    memset(state->asserted, 0, tests * sizeof *state->asserted);
    for (size_t i = 0; i < tests; i++) {
        if (!judge_run(state, mutant, i, &kinds)) {
            return false;
        }
    }
    verdict->kind = kinds.asserted ? VERDICT_KILLED_ASSERT : kinds.crashed ? VERDICT_KILLED_CRASH : VERDICT_SURVIVED;
    verdict->kind = kinds.unrun ? VERDICT_UNRUN : verdict->kind;
    return true;
}

static void remember(struct derive_state *state, struct text key, size_t index)
{
    struct arena *arena = state->run->context->arena;
    if (json_get(state->same, key) == NULL) {
        json_put(arena, state->same, key, json_integer(arena, (long long)index));
    }
}

static bool folded_verdict(struct derive_state *state, size_t index)
{
    const struct mutant *mutant = &state->run->report->mutants[index];
    struct mutant_verdict *verdict = &state->run->verdicts[index];
    if (!mutant->has_low || !mutant->low.compiled) {
        mutant_finding(state->run, "missing-o0", mutant, mutant->has_low ? "the -O0 compile failed" : "no -O0 compile");
        verdict->kind = VERDICT_UNRUN;
        return true;
    }
    struct text key = object_key(state->run->context->arena, mutant->object.hash, mutant->low.hash, mutant->file);
    const struct json_value *earlier = json_get(state->same, key);
    if (earlier == NULL) {
        remember(state, key, index);
        return live_verdict(state, mutant, verdict);
    }
    if (earlier->kind == JSON_NULL) {
        verdict->kind = VERDICT_EQUIVALENT;
        return true;
    }
    verdict->kind = VERDICT_DUPLICATE;
    verdict->original = &state->run->report->mutants[earlier->integer];
    return true;
}

static bool first_verdict(struct derive_state *state, size_t index)
{
    const struct mutant *mutant = &state->run->report->mutants[index];
    if (!live_verdict(state, mutant, &state->run->verdicts[index])) {
        return false;
    }
    if (mutant->has_low && mutant->low.compiled) {
        remember(state, object_key(state->run->context->arena, mutant->object.hash, mutant->low.hash, mutant->file), index);
    }
    return true;
}

static bool derive_mutant(struct derive_state *state, size_t index)
{
    const struct mutant *mutant = &state->run->report->mutants[index];
    if (!mutant->object.compiled) {
        state->run->verdicts[index].kind = VERDICT_UNVIABLE;
        return true;
    }
    struct text key = object_key(state->run->context->arena, mutant->object.hash, text_of(""), mutant->file);
    bool seen = json_get(state->seen, key) != NULL;
    if (!seen) {
        json_put(state->run->context->arena, state->seen, key, state->same);
    }
    bool folded = seen || text_equal(mutant->object.hash, mutant_baseline(state->run->report, mutant));
    return folded ? folded_verdict(state, index) : first_verdict(state, index);
}

static void header_baselines(struct derive_state *state)
{
    struct arena *arena = state->run->context->arena;
    const struct mutant_report *report = state->run->report;
    for (size_t i = 0; i < report->mutant_count; i++) {
        const struct mutant *mutant = &report->mutants[i];
        struct text key = object_key(arena, mutant->header_base, mutant->header_base_low, mutant->file);
        if (mutant->header != NULL && mutant->header_base_low.length > 0 && json_get(state->same, key) == NULL) {
            json_put(arena, state->same, key, json_new(arena, JSON_NULL));
        }
    }
}

static void start_state(struct derive_state *state)
{
    struct arena *arena = state->run->context->arena;
    const struct mutant_report *report = state->run->report;
    state->seen = json_new(arena, JSON_OBJECT);
    state->same = json_new(arena, JSON_OBJECT);
    state->positions = json_new(arena, JSON_OBJECT);
    state->asserted = arena_allocate(arena, (report->tests->count + 1) * sizeof *state->asserted);
    for (size_t i = 0; i < report->tests->count; i++) {
        json_put(arena, state->positions, report->tests->items[i]->string, json_integer(arena, (long long)i));
    }
    for (size_t i = 0; i < report->source_count; i++) {
        const struct mutant_source *source = &report->sources[i];
        struct text key = object_key(arena, source->baseline.hash, source->low.hash, source->file);
        if (source->baseline.compiled && source->low.compiled && json_get(state->same, key) == NULL) {
            json_put(arena, state->same, key, json_new(arena, JSON_NULL));
        }
    }
}

bool module_derive(struct module_run *run)
{
    struct derive_state state = {run, NULL, NULL, NULL, NULL};
    size_t size = (run->report->mutant_count + 1) * sizeof *run->verdicts;
    run->verdicts = arena_allocate(run->context->arena, size);
    memset(run->verdicts, 0, size);
    start_state(&state);
    header_baselines(&state);
    for (size_t i = 0; i < run->report->mutant_count; i++) {
        if (!derive_mutant(&state, i)) {
            return false;
        }
    }
    return true;
}
