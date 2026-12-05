#include "sim.h"

#include "buffer.h"
#include "pyrepr.h"
#include "pyvalue.h"

static const char *const row_keys[] = {"index", "rule", "seed", "detail", "invariant", "step", "at_ms", "kind", "digest"};
static const char *const rules[] = {"sim-invariant-violated", "sim-nondeterministic", "sim-model-divergence", "sim-crash",
                                    "sim-deadlock", "sim-timeout", "sim-init-failed", "sim-world-error"};

bool sim_has_keys(const struct json_value *object, struct name_list names)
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

bool sim_failure_rows(struct sim_run *run, const char *path, const struct json_value *rows)
{
    struct name_list keys = {row_keys, sizeof row_keys / sizeof row_keys[0]};
    struct name_list required = {row_keys, 3};
    if (rows->kind != JSON_ARRAY) {
        return sim_fail(run->context, sim_word(path), sim_word("failures must be a list"));
    }
    for (size_t i = 0; i < rows->count; i++) {
        if (!pycheck_only_keys(rows->items[i], keys) || !sim_has_keys(rows->items[i], required)) {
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
