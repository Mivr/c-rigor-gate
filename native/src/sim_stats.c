#include "sim.h"

#include "buffer.h"
#include "pyrepr.h"
#include "pyvalue.h"
#include "results_dir.h"

enum { BASE_KEYS = 6, WORLD_KEYS = 9 };

static const char *const stats_keys[] = {"count", "distinct_hashes", "failures", "schema", "seeds_run", "shards", "run_ms", "salt_sha256",
                                         "world_sha256", "invariants", "faults", "screens", "counters", "soak", "unexercised", "first"};
static const char *const counts[] = {"count", "distinct_hashes", "seeds_run", "shards"};
static const char *const row_keys[] = {"index", "rule", "seed", "detail", "invariant", "step", "at_ms", "kind", "digest"};
static const char *const rules[] = {"sim-invariant-violated", "sim-nondeterministic", "sim-model-divergence", "sim-crash",
                                    "sim-deadlock", "sim-timeout", "sim-init-failed", "sim-world-error"};

static bool has_keys(const struct json_value *object, struct name_list names)
{
    for (size_t i = 0; i < names.count; i++) {
        if (json_get_literal(object, names.names[i]) == NULL) {
            return false;
        }
    }
    return true;
}

static bool row_seed_is_hex(struct arena *arena, const struct json_value *seed)
{
    struct buffer shown;
    buffer_start(&shown, arena);
    if (seed->kind == JSON_INTEGER) {
        pystr_value(&shown, seed);
        return sim_hex_digits(buffer_text(&shown), SIM_SEED_DIGITS);
    }
    return sim_is_hex(seed, SIM_SEED_DIGITS);
}

static bool row_content(struct sim_run *run, const char *path, const struct json_value *row)
{
    struct name_list known = {rules, sizeof rules / sizeof rules[0]};
    const struct json_value *rule = json_get_literal(row, "rule");
    if (!pyvalue_hashable(judge_access(run->context), rule)) {
        return false;
    }
    if (rule->kind != JSON_STRING || !pycheck_name_in(rule->string, known) ||
        !row_seed_is_hex(run->context->arena, json_get_literal(row, "seed"))) {
        struct buffer shown;
        buffer_start(&shown, run->context->arena);
        pyrepr_value(&shown, row);
        return sim_fail(run->context, sim_word(path), (struct sim_words){"bad failure row ", buffer_text(&shown), ""});
    }
    return sim_natural(run->context, (struct sim_words){path, text_of(" failure index"), ""}, json_get_literal(row, "index"));
}

static bool failure_rows(struct sim_run *run, const char *path, const struct json_value *rows)
{
    struct name_list keys = {row_keys, sizeof row_keys / sizeof row_keys[0]};
    struct name_list required = {row_keys, 3};
    if (rows->kind != JSON_ARRAY) {
        return sim_fail(run->context, sim_word(path), sim_word("failures must be a list"));
    }
    for (size_t i = 0; i < rows->count; i++) {
        if (!pycheck_only_keys(rows->items[i], keys) || !has_keys(rows->items[i], required)) {
            return sim_fail(run->context, sim_word(path),
                            sim_word("a failure row needs index, rule and seed (and may carry ['at_ms', 'detail', 'digest', "
                                     "'invariant', 'kind', 'step'])"));
        }
        if (!row_content(run, path, rows->items[i])) {
            return false;
        }
    }
    return true;
}

static bool stats_shape(struct sim_run *run, const char *path, const struct json_value *stats)
{
    struct name_list keys = {stats_keys, sizeof stats_keys / sizeof stats_keys[0]};
    struct name_list base = {stats_keys, BASE_KEYS};
    if (!pycheck_only_keys(stats, keys) || !has_keys(stats, base)) {
        return sim_fail(run->context, sim_word(path),
                        sim_word("must be an object with the keys ['count', 'distinct_hashes', 'failures', 'schema', 'seeds_run', "
                                 "'shards'] (and optionally ['counters', 'faults', 'first', 'invariants', 'run_ms', 'salt_sha256', "
                                 "'screens', 'soak', 'unexercised', 'world_sha256'])"));
    }
    return json_is_string(json_get_literal(stats, "schema"), "sim-stats/1") ||
           sim_fail(run->context, sim_word(path), sim_word("schema must be sim-stats/1"));
}

static bool stats_counts(struct sim_run *run, const char *path, const struct json_value *stats)
{
    for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
        if (!sim_natural(run->context, (struct sim_words){path, text_of(" "), counts[i]}, json_get_literal(stats, counts[i]))) {
            return false;
        }
    }
    return true;
}

static bool stats_world(struct sim_run *run, const char *path, const struct json_value *stats)
{
    size_t present = 0;
    for (size_t i = BASE_KEYS; i < WORLD_KEYS; i++) {
        present += json_get_literal(stats, stats_keys[i]) != NULL ? 1 : 0;
    }
    if (present > 0 && present != WORLD_KEYS - BASE_KEYS) {
        return sim_fail(run->context, sim_word(path), sim_word("run_ms, salt_sha256 and world_sha256 come together"));
    }
    if (!stats_counts(run, path, stats)) {
        return false;
    }
    if (present == 0) {
        return true;
    }
    if (!sim_natural(run->context, (struct sim_words){path, text_of(" run_ms"), ""}, json_get_literal(stats, "run_ms"))) {
        return false;
    }
    return (sim_is_hex(json_get_literal(stats, "salt_sha256"), SIM_SHA_DIGITS) &&
            sim_is_hex(json_get_literal(stats, "world_sha256"), SIM_SHA_DIGITS)) ||
           sim_fail(run->context, sim_word(path), sim_word("salt_sha256 and world_sha256 must be lowercase sha256"));
}

static bool stats_invariants(struct sim_run *run, const char *path, const struct json_value *stats)
{
    const struct json_value *table = json_get_literal(stats, "invariants");
    return table == NULL || table->kind == JSON_OBJECT || sim_fail(run->context, sim_word(path), sim_word("invariants must be an object"));
}

bool sim_load_stats(struct sim_run *run, const char *path, const struct json_value **stats)
{
    struct json_value *document = NULL;
    if (!results_json(run->context, path, true, &document)) {
        return false;
    }
    *stats = document;
    return stats_shape(run, path, document) && stats_world(run, path, document) && stats_invariants(run, path, document) &&
           failure_rows(run, path, json_get_literal(document, "failures"));
}
