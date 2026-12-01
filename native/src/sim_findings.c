#include "sim.h"

#include "pyvalue.h"

#include <stdlib.h>
#include <string.h>

struct reached_facts {
    bool *marks;
    size_t *todo;
    size_t count;
};

static bool is_sim_target(const struct sim_run *run, struct text label)
{
    const struct facts *facts = facts_find(&run->facts, label);
    return facts != NULL && text_is(facts->kind, "c_sim");
}

static int compare_result(const void *key, const void *item)
{
    return text_compare(*(const struct text *)key, ((const struct sim_result *)item)->label);
}

static const struct sim_result *result_find(const struct sim_run *run, struct text label)
{
    return run->results.count == 0 ? NULL : bsearch(&label, run->results.items, run->results.count, sizeof *run->results.items, compare_result);
}

static bool check_labels(struct sim_run *run)
{
    for (size_t i = 0; i < run->results.count; i++) {
        if (!is_sim_target(run, run->results.items[i].label)) {
            return sim_fail(run->context, sim_name(run->results.items[i].label),
                            sim_word("a sim result for something that is not a c_sim target of the facts"));
        }
    }
    for (size_t i = 0; i < run->regressions.count; i++) {
        if (!is_sim_target(run, run->regressions.items[i].label)) {
            struct sim_words why = {"", run->regressions.items[i].label, " is not a c_sim target of the facts"};
            return sim_fail(run->context, sim_word("regressions"), why);
        }
    }
    for (size_t i = 0; i < run->modules.count; i++) {
        if (facts_find(&run->facts, run->modules.items[i]) == NULL) {
            return sim_fail(run->context, sim_word("policy"), (struct sim_words){"module ", run->modules.items[i], " has no facts"});
        }
    }
    return true;
}

static void reach(const struct sim_run *run, struct text label, struct reached_facts *reached)
{
    const struct facts *facts = facts_find(&run->facts, label);
    size_t position = facts == NULL ? 0 : (size_t)(facts - run->facts.items);
    if (facts != NULL && !reached->marks[position]) {
        reached->marks[position] = true;
        reached->todo[reached->count++] = position;
    }
}

static const bool *closure(const struct sim_run *run)
{
    size_t count = run->facts.count;
    struct reached_facts reached = {arena_allocate(run->context->arena, (count + 1) * sizeof(bool)),
                                    arena_allocate(run->context->arena, (count + 1) * sizeof(size_t)), 0};
    memset(reached.marks, 0, (count + 1) * sizeof *reached.marks);
    for (size_t i = 0; i < count; i++) {
        if (text_is(run->facts.items[i].kind, "c_sim")) {
            reach(run, run->facts.items[i].label, &reached);
        }
    }
    while (reached.count > 0) {
        const struct text_set *deps = &run->facts.items[reached.todo[--reached.count]].deps;
        for (size_t i = 0; i < deps->count; i++) {
            reach(run, deps->items[i], &reached);
        }
    }
    return reached.marks;
}

static bool unexercised_findings(struct sim_run *run, const struct sim_result *result)
{
    const struct json_value *listed = json_get_literal(result->stats, "unexercised");
    bool valid = listed == NULL || listed->kind == JSON_ARRAY;
    for (size_t i = 0; valid && listed != NULL && i < listed->count; i++) {
        valid = listed->items[i]->kind == JSON_STRING && regex_fullmatch(&run->patterns.label, listed->items[i]->string);
    }
    if (!valid) {
        return sim_fail(run->context, sim_word("stats"), sim_word("unexercised must be a list of module labels"));
    }
    for (size_t i = 0; listed != NULL && i < listed->count; i++) {
        if (text_set_has(&run->modules, listed->items[i]->string)) {
            struct json_value *finding = judge_target_finding(run->context, "sim-module-unexercised", result->label);
            json_put_literal(run->context->arena, finding, "module", listed->items[i]);
        }
    }
    return true;
}

static bool module_findings(struct sim_run *run)
{
    const bool *reached = closure(run);
    for (size_t i = 0; i < run->modules.count; i++) {
        if (!reached[facts_find(&run->facts, run->modules.items[i]) - run->facts.items]) {
            struct json_value *finding = judge_finding(run->context, "sim-module-unreached", SEVERITY_ERROR);
            json_put_text(run->context->arena, finding, "module", run->modules.items[i]);
        }
    }
    for (size_t i = 0; i < run->results.count; i++) {
        if (!unexercised_findings(run, &run->results.items[i])) {
            return false;
        }
    }
    return true;
}

static bool has_targets(const struct sim_run *run)
{
    for (size_t i = 0; i < run->facts.count; i++) {
        if (text_is(run->facts.items[i].kind, "c_sim")) {
            return true;
        }
    }
    return false;
}

static bool product_findings(struct sim_run *run)
{
    bool some = has_targets(run);
    bool absent = !some || (run->policy.target.length > 0 && !is_sim_target(run, run->policy.target));
    if (run->policy.required && absent) {
        judge_target_finding(run->context, "sim-missing-target", run->policy.target);
        return true;
    }
    return !some || module_findings(run);
}

static void failure_findings(struct sim_run *run, const struct sim_result *result)
{
    static const char *const left_out[] = {"rule"};
    struct arena *arena = run->context->arena;
    for (size_t i = 0; i < result->failures->count; i++) {
        const struct json_value *row = result->failures->items[i];
        struct json_value *finding = judge_target_finding(run->context, "", result->label);
        struct json_value *extra = json_copy_without(arena, row, left_out, 1);
        json_set_literal(arena, finding, "rule", json_get_literal(row, "rule"));
        for (size_t j = 0; j < extra->count; j++) {
            json_put(arena, finding, extra->members[j].key, extra->members[j].value);
        }
    }
}

static bool world_findings(struct sim_run *run, const struct sim_result *result, const unsigned char *world)
{
    if (!sim_check_seeds(run, result, world) || !sim_check_soak(run, result, world)) {
        return false;
    }
    failure_findings(run, result);
    if (!sim_seed_findings(run, result)) {
        return false;
    }
    sim_mode_findings(run, result);
    bool soaked = run->policy.target.length == 0 || text_equal(run->policy.target, result->label);
    return sim_spec_findings(run, result) && (!soaked || sim_soak_findings(run, result));
}

static bool result_findings(struct sim_run *run, const struct sim_result *result)
{
    const struct json_value *world = json_get_literal(result->stats, "world_sha256");
    const struct json_value *salt = json_get_literal(result->stats, "salt_sha256");
    if (world == NULL) {
        failure_findings(run, result);
        if (result->failures->count == 0) {
            judge_target_finding(run->context, "sim-world-error", result->label);
        }
        return true;
    }
    if (!text_equal(salt->string, run->salt.ident)) {
        struct sim_words why = {"the run used another salt than the grader's (salt_sha256 ", salt->string, ")"};
        return sim_fail(run->context, sim_name(result->label), why);
    }
    unsigned char bytes[SIM_SHA_BYTES];
    sim_hex_bytes(world->string, bytes);
    return world_findings(run, result, bytes);
}

static struct text_set seeds_of(struct sim_run *run, const struct sim_result *result)
{
    size_t count = result == NULL ? 0 : result->rows.count + result->failures->count;
    struct text *seeds = arena_allocate(run->context->arena, (count + 1) * sizeof *seeds);
    struct text_set ran;
    count = 0;
    for (size_t i = 0; result != NULL && i < result->rows.count; i++) {
        seeds[count++] = result->rows.items[i].seed;
    }
    for (size_t i = 0; result != NULL && i < result->failures->count; i++) {
        const struct json_value *seed = json_get_literal(result->failures->items[i], "seed");
        seeds[count] = seed->string;
        count += seed->kind == JSON_STRING ? 1 : 0;
    }
    text_set_build(run->context->arena, seeds, count, &ran);
    return ran;
}

static void regression_findings(struct sim_run *run, const struct regression *regression)
{
    struct text_set ran = seeds_of(run, result_find(run, regression->label));
    for (size_t i = 0; i < regression->values.count; i++) {
        if (!text_set_has(&ran, regression->values.items[i])) {
            struct json_value *finding = judge_target_finding(run->context, "sim-regression-missing", regression->label);
            json_put_text(run->context->arena, finding, "seed", regression->values.items[i]);
        }
    }
}

static bool known_tier(struct sim_run *run)
{
    struct pyaccess access = judge_access(run->context);
    bool merge = json_is_string(run->tier_value, "merge");
    run->tier = merge ? SIM_MERGE : SIM_NIGHTLY;
    if (merge || json_is_string(run->tier_value, "nightly")) {
        return true;
    }
    return pyvalue_hashable(access, run->tier_value) && pyaccess_key_error(access, run->tier_value);
}

bool sim_judge_results(struct sim_run *run)
{
    if (!check_labels(run) || !product_findings(run) || !known_tier(run)) {
        return false;
    }
    for (size_t i = 0; i < run->facts.count; i++) {
        const struct facts *target = &run->facts.items[i];
        const struct sim_result *result = result_find(run, target->label);
        if (text_is(target->kind, "c_sim") && result == NULL) {
            judge_target_finding(run->context, "sim-not-run", target->label);
        }
        if (result != NULL && !result_findings(run, result)) {
            return false;
        }
    }
    for (size_t i = 0; i < run->regressions.count; i++) {
        regression_findings(run, &run->regressions.items[i]);
    }
    return true;
}
