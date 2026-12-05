#include "sim.h"

#include "results_dir.h"

enum { BASE_KEYS = 6, WORLD_KEYS = 9 };

static const char *const stats_keys[] = {"count", "distinct_hashes", "failures", "schema", "seeds_run", "shards", "run_ms", "salt_sha256",
                                         "world_sha256", "invariants", "faults", "screens", "counters", "soak", "unexercised", "first"};
static const char *const counts[] = {"count", "distinct_hashes", "seeds_run", "shards"};

static bool stats_shape(struct sim_run *run, const char *path, const struct json_value *stats)
{
    struct name_list keys = {stats_keys, sizeof stats_keys / sizeof stats_keys[0]};
    struct name_list base = {stats_keys, BASE_KEYS};
    if (!pycheck_only_keys(stats, keys) || !sim_has_keys(stats, base)) {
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
           sim_failure_rows(run, path, json_get_literal(document, "failures"));
}
