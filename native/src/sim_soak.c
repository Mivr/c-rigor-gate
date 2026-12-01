#include "sim.h"

#include "file_io.h"
#include "results_dir.h"
#include "sha256.h"

const char *const sim_soak_checks[SIM_SOAK_CHECK_COUNT] = {"I11", "I12", "I13"};
static const char *const soak_keys[] = {"checked", "days", "failures", "salt_sha256", "schema", "seed", "state_hash", "trace_hash", "uploads", "world_sha256"};
static const char *const failure_keys[] = {"assertion", "day"};
static const char *const stats_soak_keys[] = {"days", "failures"};

static bool exact_object(const struct json_value *value, struct name_list names)
{
    return value->kind == JSON_OBJECT && value->count == names.count && pycheck_exact_keys(value, names);
}

static bool soak_shape(struct sim_run *run, const char *path, const struct json_value *soak)
{
    struct name_list keys = {soak_keys, sizeof soak_keys / sizeof soak_keys[0]};
    if (!exact_object(soak, keys) || !json_is_string(json_get_literal(soak, "schema"), "sim-soak/1")) {
        return sim_fail(run->context, sim_word(path),
                        sim_word("must be an object with exactly the keys ['checked', 'days', 'failures', 'salt_sha256', 'schema', 'seed', "
                                 "'state_hash', 'trace_hash', 'uploads', 'world_sha256'] and schema sim-soak/1"));
    }
    return sim_natural(run->context, (struct sim_words){path, text_of(" days"), ""}, json_get_literal(soak, "days")) &&
           sim_natural(run->context, (struct sim_words){path, text_of(" uploads"), ""}, json_get_literal(soak, "uploads"));
}

static bool soak_checked(struct sim_run *run, const char *path, const struct json_value *checked)
{
    struct name_list names = {sim_soak_checks, SIM_SOAK_CHECK_COUNT};
    if (!exact_object(checked, names)) {
        return sim_fail(run->context, sim_word(path), sim_word("checked must have exactly ['I11', 'I12', 'I13']"));
    }
    for (size_t i = 0; i < names.count; i++) {
        struct sim_words where = {path, text_of(" checked."), sim_soak_checks[i]};
        if (!sim_natural(run->context, where, json_get_literal(checked, sim_soak_checks[i]))) {
            return false;
        }
    }
    return true;
}

static bool soak_hashes(struct sim_run *run, const char *path, const struct json_value *soak)
{
    bool valid = sim_is_hex(json_get_literal(soak, "salt_sha256"), SIM_SHA_DIGITS) &&
                 sim_is_hex(json_get_literal(soak, "world_sha256"), SIM_SHA_DIGITS) &&
                 sim_is_hex(json_get_literal(soak, "seed"), SIM_SEED_DIGITS) &&
                 sim_is_hex(json_get_literal(soak, "state_hash"), SIM_SEED_DIGITS) &&
                 sim_is_hex(json_get_literal(soak, "trace_hash"), SIM_SEED_DIGITS);
    return valid || sim_fail(run->context, sim_word(path), sim_word("the hashes and the seed must be lowercase hex"));
}

static bool soak_failures(struct sim_run *run, const char *path, const struct json_value *failures)
{
    struct name_list keys = {failure_keys, 2};
    if (failures->kind != JSON_ARRAY) {
        return sim_fail(run->context, sim_word(path), sim_word("failures must be a list"));
    }
    for (size_t i = 0; i < failures->count; i++) {
        const struct json_value *item = failures->items[i];
        const struct json_value *assertion = exact_object(item, keys) ? json_get_literal(item, "assertion") : NULL;
        if (assertion == NULL || assertion->kind != JSON_STRING || assertion->string.length == 0) {
            return sim_fail(run->context, sim_word(path), sim_word("a soak failure is {assertion, day}"));
        }
        if (!sim_natural(run->context, (struct sim_words){path, text_of(" failure day"), ""}, json_get_literal(item, "day"))) {
            return false;
        }
    }
    return true;
}

bool sim_load_soak(struct sim_run *run, const char *path, struct sim_result *result)
{
    struct text bytes;
    struct json_value *soak = NULL;
    if (!results_json(run->context, path, true, &soak) || !soak_shape(run, path, soak) ||
        !soak_checked(run, path, json_get_literal(soak, "checked")) || !soak_hashes(run, path, soak) ||
        !soak_failures(run, path, json_get_literal(soak, "failures")) ||
        !file_read(run->context->arena, path, &bytes, run->context->failure)) {
        return false;
    }
    result->soak = soak;
    result->soak_sha = sha256_text(run->context->arena, bytes);
    return true;
}

bool sim_check_soak(struct sim_run *run, const struct sim_result *result, const unsigned char *world)
{
    static const unsigned long long soak_index = 1ULL << 32;
    const struct json_value *soak = result->soak;
    const struct json_value *stats = result->stats;
    if (soak == NULL) {
        return true;
    }
    if (sim_soak_required(run) == 0) {
        struct sim_words why = {"a soak result at the ", run->tier_value->string, " tier, which demands no soak"};
        return sim_fail(run->context, sim_name(result->label), why);
    }
    if (!text_equal(json_get_literal(soak, "world_sha256")->string, json_get_literal(stats, "world_sha256")->string) ||
        !text_equal(json_get_literal(soak, "salt_sha256")->string, json_get_literal(stats, "salt_sha256")->string)) {
        return sim_fail(run->context, sim_name(result->label), sim_word("the soak ran another world or salt than the seeds"));
    }
    struct text seed = sim_seed(run->context->arena, &run->salt, world, soak_index);
    return text_equal(json_get_literal(soak, "seed")->string, seed) ||
           sim_fail(run->context, sim_name(result->label), sim_word("the soak's seed is not the one the salt and the world give"));
}

static bool stats_soak_shape(struct sim_run *run, const struct json_value *soak)
{
    struct name_list keys = {stats_soak_keys, 2};
    bool valid = exact_object(soak, keys) && json_is_natural(json_get_literal(soak, "days")) &&
                 json_get_literal(soak, "failures")->kind == JSON_ARRAY;
    return valid || sim_fail(run->context, sim_word("stats"), sim_word("soak must be an object with `days` and `failures`"));
}

static bool assertion_findings(struct sim_run *run, const struct sim_result *result, const struct json_value *failures)
{
    struct name_list keys = {failure_keys, 2};
    for (size_t i = 0; i < failures->count; i++) {
        const struct json_value *item = failures->items[i];
        if (!exact_object(item, keys) || json_get_literal(item, "day")->kind != JSON_INTEGER ||
            json_get_literal(item, "assertion")->kind != JSON_STRING) {
            return sim_fail(run->context, sim_word("stats"), sim_word("a soak failure is {assertion, day}"));
        }
        struct json_value *finding = judge_target_finding(run->context, "soak-assertion", result->label);
        json_put_literal(run->context->arena, finding, "assertion", json_get_literal(item, "assertion"));
        json_put_literal(run->context->arena, finding, "day", json_get_literal(item, "day"));
    }
    return true;
}

static void vacuous_checks(struct sim_run *run, const struct sim_result *result)
{
    const struct json_value *checked = json_get_literal(result->soak, "checked");
    for (size_t i = 0; i < SIM_SOAK_CHECK_COUNT; i++) {
        struct text name = text_of(sim_soak_checks[i]);
        bool capacity = run->policy.has_capacity && text_is(name, "I12");
        bool required = capacity || text_set_has(&run->spec.lists[SIM_INVARIANTS], name);
        if (required && json_number_equals(json_get(checked, name), 0)) {
            struct json_value *finding = judge_target_finding(run->context, "sim-vacuous", result->label);
            json_put_text(run->context->arena, finding, "soak", name);
            json_put_literal(run->context->arena, finding, "count", json_integer(run->context->arena, 0));
        }
    }
}

static const struct json_value *soak_of(const struct sim_result *result)
{
    const struct json_value *soak = json_get_literal(result->stats, "soak");
    if (result->soak != NULL) {
        return result->soak;
    }
    return soak != NULL && soak->kind == JSON_NULL ? NULL : soak;
}

bool sim_soak_findings(struct sim_run *run, const struct sim_result *result)
{
    struct arena *arena = run->context->arena;
    const struct json_value *soak = soak_of(result);
    long long need = sim_soak_required(run);
    if (soak != NULL && result->soak == NULL && !stats_soak_shape(run, soak)) {
        return false;
    }
    struct json_value *days = soak == NULL ? json_integer(arena, 0) : json_get_literal(soak, "days");
    if (json_natural_below(days, need)) {
        struct json_value *finding = judge_target_finding(run->context, "soak-too-short", result->label);
        json_put_literal(arena, finding, "required_days", json_integer(arena, need));
        json_put_literal(arena, finding, "days", days);
    }
    if (soak != NULL && !assertion_findings(run, result, json_get_literal(soak, "failures"))) {
        return false;
    }
    if (result->soak != NULL) {
        vacuous_checks(run, result);
    }
    return true;
}
