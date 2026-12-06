#include "mutants_perf.h"

#include "buffer.h"
#include "perf_judge.h"

struct perf_state {
    struct module_run *run;
    const struct module_perf *perf;
    const struct perf_class **usable;
    size_t usable_count;
    struct json_value *kills;
    size_t survivors;
};

static struct perf_records records_of(const struct json_value *list)
{
    return perf_records_of(list->items, list->count);
}

static struct json_value *target_finding(struct perf_state *state, const char *rule, const struct perf_class *class)
{
    struct json_value *finding = module_finding(state->run, rule);
    json_put_literal(state->run->context->arena, finding, "target", json_string(state->run->context->arena, class->target));
    return finding;
}

static void missing_evidence(struct perf_state *state, const struct perf_class *class, struct text mutant)
{
    struct arena *arena = state->run->context->arena;
    json_put_literal(arena, target_finding(state, "perf-evidence-missing", class), "mutant", json_string(arena, mutant));
}

static void baseline_finding(struct perf_state *state, const struct perf_class *class, const char *rule, struct text reason)
{
    struct arena *arena = state->run->context->arena;
    if (state->survivors == 0) {
        return;
    }
    struct json_value *finding = target_finding(state, rule, class);
    json_put_literal(arena, finding, "class", json_string(arena, class->cost_class));
    if (reason.length > 0) {
        json_put_literal(arena, finding, "reason", json_string(arena, reason));
    }
}

static bool unusable_baseline(struct perf_state *state, const struct perf_class *class, const struct perf_records *records)
{
    struct arena *arena = state->run->context->arena;
    if (perf_usable(records) == PERF_UNAVAILABLE) {
        if (state->survivors > 0 && !perf_worker_counts(judge_access(state->run->context), records)) {
            return false;
        }
        baseline_finding(state, class, "perf-counter-unavailable", text_of(""));
        return true;
    }
    baseline_finding(state, class, "perf-baseline-bad", buffer_wrapped(arena, "not ok (", perf_status_of(arena, records)->string, ")"));
    return true;
}

static bool judge_baseline(struct perf_state *state, const struct perf_class *class, const struct json_value *target)
{
    struct perf_records records = records_of(json_get_literal(target, "baseline"));
    struct json_value *exceeded = NULL;
    if (perf_usable(&records) != PERF_USABLE) {
        return unusable_baseline(state, class, &records);
    }
    if (!perf_exceeded(judge_access(state->run->context), class->cost_class, &records, &exceeded)) {
        return false;
    }
    if (exceeded->count > 0) {
        baseline_finding(state, class, "perf-baseline-bad", buffer_wrapped(state->run->context->arena, "outside ", class->cost_class, ""));
        return true;
    }
    state->usable[state->usable_count++] = class;
    return true;
}

static bool judge_baselines(struct perf_state *state)
{
    const struct planned_module *module = state->perf->module;
    state->usable = arena_allocate(state->run->context->arena, (module->perf_count + 1) * sizeof *state->usable);
    for (size_t i = 0; i < module->perf_count; i++) {
        const struct json_value *target = json_get(state->perf->evidence, module->perf[i].target);
        if (target == NULL) {
            missing_evidence(state, &module->perf[i], text_of("*"));
        } else if (!judge_baseline(state, &module->perf[i], target)) {
            return false;
        }
    }
    return true;
}

static bool timed_out(const struct json_value *records)
{
    for (size_t i = 0; i < records->count; i++) {
        if (json_is_string(json_get_literal(records->items[i], "status"), "timeout")) {
            return true;
        }
    }
    return false;
}

static struct json_value *timeout_evidence(struct arena *arena)
{
    static const char *const zeros[] = {"n1", "n2", "count1", "count2", "limit"};
    struct json_value *evidence = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, evidence, "counter", json_literal(arena, "timeout"));
    json_put_literal(arena, evidence, "ratio", json_literal(arena, "inf"));
    for (size_t i = 0; i < sizeof zeros / sizeof zeros[0]; i++) {
        json_put_literal(arena, evidence, zeros[i], json_integer(arena, 0));
    }
    return evidence;
}

static bool mutant_kill(struct perf_state *state, const struct perf_class *class, const struct json_value *list, struct json_value **evidence)
{
    struct perf_records records = records_of(list);
    struct json_value *exceeded = NULL;
    *evidence = NULL;
    if (timed_out(list)) {
        *evidence = timeout_evidence(state->run->context->arena);
        return true;
    }
    if (perf_usable(&records) != PERF_USABLE) {
        return perf_usable(&records) != PERF_UNAVAILABLE || perf_worker_counts(judge_access(state->run->context), &records);
    }
    if (!perf_exceeded(judge_access(state->run->context), class->cost_class, &records, &exceeded)) {
        return false;
    }
    *evidence = exceeded->count > 0 ? exceeded->items[0] : NULL;
    return true;
}

static bool judge_survivor(struct perf_state *state, const struct mutant *mutant)
{
    struct arena *arena = state->run->context->arena;
    for (size_t i = 0; i < state->usable_count; i++) {
        const struct perf_class *class = state->usable[i];
        const struct json_value *target = json_get(state->perf->evidence, class->target);
        const struct json_value *records = json_get(json_get_literal(target, "mutants"), mutant->ident);
        struct json_value *evidence = NULL;
        if (records == NULL) {
            missing_evidence(state, class, mutant->ident);
            continue;
        }
        if (!mutant_kill(state, class, records, &evidence)) {
            return false;
        }
        if (evidence != NULL && json_get(state->kills, mutant->ident) == NULL) {
            json_put_literal(arena, evidence, "target", json_string(arena, class->target));
            json_put_literal(arena, evidence, "class", json_string(arena, class->cost_class));
            json_put(arena, state->kills, mutant->ident, evidence);
        }
    }
    return true;
}

static struct json_value *killed_item(struct arena *arena, const struct json_value *evidence, const struct mutant *mutant)
{
    struct json_value *item = json_copy_without(arena, evidence, NULL, 0);
    json_put_literal(arena, item, "id", json_string(arena, mutant->ident));
    json_put_literal(arena, item, "at", json_string(arena, mutant_place(arena, mutant)));
    return item;
}

static struct json_value *apply_kills(struct perf_state *state)
{
    struct arena *arena = state->run->context->arena;
    struct json_value *killed = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < state->run->report->mutant_count; i++) {
        const struct mutant *mutant = &state->run->report->mutants[i];
        struct mutant_verdict *verdict = &state->run->verdicts[i];
        const struct json_value *evidence = verdict->kind == VERDICT_SURVIVED ? json_get(state->kills, mutant->ident) : NULL;
        if (evidence != NULL) {
            verdict->kind = VERDICT_KILLED_PERF;
            json_append(arena, killed, killed_item(arena, evidence, mutant));
        }
    }
    return killed;
}

static size_t count_survivors(const struct module_run *run)
{
    size_t count = 0;
    for (size_t i = 0; i < run->report->mutant_count; i++) {
        count += run->verdicts[i].kind == VERDICT_SURVIVED ? 1 : 0;
    }
    return count;
}

bool mutants_perf_apply(struct module_run *run, const struct module_perf *perf, struct json_value **summary)
{
    struct arena *arena = run->context->arena;
    struct perf_state state = {run, perf, NULL, 0, json_new(arena, JSON_OBJECT), count_survivors(run)};
    struct json_value *targets = json_new(arena, JSON_ARRAY);
    if (!judge_baselines(&state)) {
        return false;
    }
    for (size_t i = 0; i < run->report->mutant_count; i++) {
        if (run->verdicts[i].kind == VERDICT_SURVIVED && !judge_survivor(&state, &run->report->mutants[i])) {
            return false;
        }
    }
    for (size_t i = 0; i < perf->module->perf_count; i++) {
        json_append(arena, targets, json_string(arena, perf->module->perf[i].target));
    }
    *summary = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, *summary, "targets", targets);
    json_put_literal(arena, *summary, "candidates", json_integer(arena, (long long)state.survivors));
    json_put_literal(arena, *summary, "killed", apply_kills(&state));
    return true;
}
