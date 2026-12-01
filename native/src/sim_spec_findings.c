#include "sim.h"

#include "pyset.h"
#include "pyvalue.h"

struct count_keys {
    const char *names[2];
    const char *before;
    const char *after;
};

static const struct count_keys invariant_keys = {{"checked", "violated"}, "('checked', 'violated') entry ",
                                                 " must be an object with the integers ['checked', 'violated']"};
static const struct count_keys fault_keys = {{"fired", "observed"}, "('fired', 'observed') entry ",
                                             " must be an object with the integers ['fired', 'observed']"};

static const struct json_value *stats_table(struct sim_run *run, const struct sim_result *result, const char *key)
{
    const struct json_value *table = json_get_literal(result->stats, key);
    return table != NULL ? table : json_new(run->context->arena, JSON_OBJECT);
}

static bool counts_of(struct sim_run *run, const struct json_value *table, struct text name, const struct count_keys *keys)
{
    const struct json_value *row = json_get(table, name);
    if (row == NULL || row->kind == JSON_NULL) {
        return true;
    }
    if (row->kind == JSON_OBJECT && row->count == 2 && pycheck_exact_keys(row, (struct name_list){keys->names, 2}) &&
        json_is_natural(json_get_literal(row, keys->names[0])) && json_is_natural(json_get_literal(row, keys->names[1]))) {
        return true;
    }
    return sim_fail(run->context, sim_word("stats"), (struct sim_words){keys->before, name, keys->after});
}

static struct json_value *count_at(struct arena *arena, const struct json_value *table, struct text name, const char *key)
{
    struct json_value *count = json_get_literal(json_get(table, name), key);
    return count != NULL ? count : json_integer(arena, 0);
}

static bool seen_invariants(struct sim_run *run, const struct sim_result *result, struct text_set *seen)
{
    const struct json_value *failures = result->failures;
    struct text *names = arena_allocate(run->context->arena, (failures->count + 1) * sizeof *names);
    size_t count = 0;
    for (size_t i = 0; i < failures->count; i++) {
        const struct json_value *invariant = json_get_literal(failures->items[i], "invariant");
        if (invariant != NULL && !pyvalue_hashable(judge_access(run->context), invariant)) {
            return false;
        }
        if (invariant != NULL && invariant->kind == JSON_STRING) {
            names[count++] = invariant->string;
        }
    }
    text_set_build(run->context->arena, names, count, seen);
    return true;
}

static bool invariant_names(struct sim_run *run, const struct json_value *table, struct json_value **sorted)
{
    struct arena *arena = run->context->arena;
    const struct text_set *listed = &run->spec.lists[SIM_INVARIANTS];
    const struct json_value *items = NULL;
    if (!pyvalue_hashable_items(judge_access(run->context), table, &items)) {
        return false;
    }
    struct json_value *names = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < listed->count; i++) {
        json_append(arena, names, json_string(arena, listed->items[i]));
    }
    for (size_t i = 0; i < items->count; i++) {
        json_append(arena, names, items->items[i]);
    }
    return pyset_sorted(judge_access(run->context), names->items, names->count, sorted);
}

static void invariant_findings(struct sim_run *run, const struct sim_result *result, struct text name, const struct text_set *seen)
{
    struct arena *arena = run->context->arena;
    const struct json_value *table = json_get_literal(result->stats, "invariants");
    struct json_value *checked = count_at(arena, table, name, "checked");
    struct json_value *violated = count_at(arena, table, name, "violated");
    if (text_set_has(&run->spec.lists[SIM_INVARIANTS], name) && json_natural_below(checked, run->spec.min_checked)) {
        struct json_value *finding = judge_target_finding(run->context, "sim-vacuous", result->label);
        json_put_text(arena, finding, "invariant", name);
        json_put_literal(arena, finding, "count", checked);
    }
    if (!json_natural_below(violated, 1) && !text_set_has(seen, name)) {
        struct json_value *finding = judge_target_finding(run->context, "sim-invariant-violated", result->label);
        json_put_text(arena, finding, "invariant", name);
        json_put_literal(arena, finding, "count", violated);
    }
}

static bool check_invariants(struct sim_run *run, const struct sim_result *result)
{
    struct text_set seen;
    struct json_value *names = NULL;
    const struct json_value *table = stats_table(run, result, "invariants");
    if (!seen_invariants(run, result, &seen) || !invariant_names(run, table, &names)) {
        return false;
    }
    for (size_t i = 0; i < names->count; i++) {
        if (names->items[i]->kind != JSON_STRING) {
            continue;
        }
        if (!counts_of(run, table, names->items[i]->string, &invariant_keys)) {
            return false;
        }
        invariant_findings(run, result, names->items[i]->string, &seen);
    }
    return true;
}

static bool check_faults(struct sim_run *run, const struct sim_result *result)
{
    struct arena *arena = run->context->arena;
    const struct json_value *table = stats_table(run, result, "faults");
    for (size_t i = 0; i < run->spec.faults->count; i++) {
        struct text name = run->spec.faults->items[i]->string;
        if (!counts_of(run, table, name, &fault_keys)) {
            return false;
        }
        struct json_value *fired = count_at(arena, table, name, "fired");
        struct json_value *observed = count_at(arena, table, name, "observed");
        if (json_natural_below(fired, run->spec.min_fired) || json_natural_below(observed, 1)) {
            struct json_value *finding = judge_target_finding(run->context, "fault-not-observed", result->label);
            json_put_text(arena, finding, "fault", name);
            json_put_literal(arena, finding, "fired", fired);
            json_put_literal(arena, finding, "observed", observed);
        }
    }
    return true;
}

static bool reached_screens(struct sim_run *run, const struct sim_result *result, struct text_set *reached)
{
    const struct json_value *screens = json_get_literal(result->stats, "screens");
    reached->count = 0;
    if (screens == NULL) {
        return true;
    }
    size_t count = screens->kind == JSON_ARRAY ? screens->count : 0;
    bool valid = screens->kind == JSON_ARRAY;
    struct text *names = arena_allocate(run->context->arena, (count + 1) * sizeof *names);
    for (size_t i = 0; valid && i < count; i++) {
        valid = screens->items[i]->kind == JSON_STRING;
        names[i] = screens->items[i]->string;
    }
    if (valid) {
        text_set_build(run->context->arena, names, count, reached);
    }
    return valid || sim_fail(run->context, sim_word("stats"), sim_word("screens must be a list of names"));
}

static bool check_screens(struct sim_run *run, const struct sim_result *result)
{
    struct arena *arena = run->context->arena;
    const struct text_set *screens = &run->spec.lists[SIM_SCREENS];
    struct text_set reached;
    if (!reached_screens(run, result, &reached)) {
        return false;
    }
    for (size_t i = 0; i < screens->count; i++) {
        if (!text_set_has(&reached, screens->items[i])) {
            struct json_value *finding = judge_target_finding(run->context, "sim-vacuous", result->label);
            json_put_text(arena, finding, "screen", screens->items[i]);
            json_put_literal(arena, finding, "count", json_integer(arena, 0));
        }
    }
    return true;
}

static bool counters_valid(const struct json_value *counters)
{
    bool valid = counters->kind == JSON_OBJECT;
    for (size_t i = 0; valid && i < counters->count; i++) {
        valid = json_is_natural(counters->members[i].value);
    }
    return valid;
}

static bool check_counters(struct sim_run *run, const struct sim_result *result)
{
    struct arena *arena = run->context->arena;
    const struct json_value *counters = stats_table(run, result, "counters");
    const struct text_set *zero = &run->spec.lists[SIM_ZERO_COUNTERS];
    if (!counters_valid(counters)) {
        return sim_fail(run->context, sim_word("stats"), sim_word("counters must be an object of non-negative integers"));
    }
    for (size_t i = 0; i < zero->count; i++) {
        struct json_value *value = json_get(counters, zero->items[i]);
        if (value == NULL || !json_number_equals(value, 0)) {
            struct json_value *finding = judge_target_finding(run->context, "sim-stats-counter", result->label);
            json_put_text(arena, finding, "counter", zero->items[i]);
            json_put_literal(arena, finding, "value", value != NULL ? value : json_integer(arena, -1));
        }
    }
    return true;
}

bool sim_spec_findings(struct sim_run *run, const struct sim_result *result)
{
    return check_invariants(run, result) && check_faults(run, result) && check_screens(run, result) && check_counters(run, result);
}
