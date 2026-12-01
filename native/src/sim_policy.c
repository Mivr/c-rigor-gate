#include "sim.h"

#include "applicability.h"
#include "applicability_table.h"
#include "buffer.h"
#include "grade_policy.h"
#include "pyrepr.h"

#include <math.h>
#include <stdlib.h>

static const char *const tier_names[] = {"merge", "nightly"};
static const char *const sim_keys[] = {"required", "target", "profiles", "seeds", "soak_days"};
static const char *const row_keys[] = {"event", "bound", "rate_per_day"};

static bool row_shape(struct sim_run *run, const struct json_member *row)
{
    struct name_list keys = {row_keys, sizeof row_keys / sizeof row_keys[0]};
    struct sim_words where = {"[soak.capacity.", row->key, "]"};
    if (!regex_fullmatch(&run->patterns.name, row->key)) {
        return sim_fail(run->context, where, sim_word("odd name"));
    }
    if (!sim_only_keys(run->context, where, row->value, keys)) {
        return false;
    }
    const struct json_value *event = json_get_literal(row->value, "event");
    if (row->value->count != keys.count || event->kind != JSON_STRING || event->string.length == 0) {
        return sim_fail(run->context, where, sim_word("needs `event` (text), `bound` and `rate_per_day` (positive integers)"));
    }
    return true;
}

static bool capacity_row(struct sim_run *run, const struct json_member *row)
{
    if (!row_shape(run, row)) {
        return false;
    }
    const struct json_value *bound = json_get_literal(row->value, "bound");
    const struct json_value *rate = json_get_literal(row->value, "rate_per_day");
    struct sim_words bound_where = {"[soak.capacity.", row->key, "] bound"};
    struct sim_words rate_where = {"[soak.capacity.", row->key, "] rate_per_day"};
    if (!sim_integer(run->context, bound_where, bound, 1) || !sim_integer(run->context, rate_where, rate, 1)) {
        return false;
    }
    long long days = (long long)ceil((double)(2 * bound->integer) / (double)rate->integer);
    run->policy.capacity_days = days > run->policy.capacity_days ? days : run->policy.capacity_days;
    run->policy.has_capacity = true;
    return true;
}

static bool load_capacity(struct sim_run *run)
{
    static const char *const keys[] = {"capacity"};
    const struct json_value *soak = json_get_literal(run->document, "soak");
    if (soak == NULL) {
        return true;
    }
    if (!sim_only_keys(run->context, sim_word("[soak]"), soak, (struct name_list){keys, 1})) {
        return false;
    }
    const struct json_value *rows = json_get_literal(soak, "capacity");
    if (rows != NULL && rows->kind != JSON_OBJECT) {
        return sim_fail(run->context, sim_word("[soak.capacity]"), sim_word("must be a table of tables"));
    }
    const struct json_member *members = rows == NULL ? NULL : json_sorted_members(run->context->arena, rows);
    for (size_t i = 0; members != NULL && i < rows->count; i++) {
        if (!capacity_row(run, &members[i])) {
            return false;
        }
    }
    return true;
}

static bool load_tiers(struct sim_run *run, const char *where, const struct json_value *table, long long *values)
{
    struct name_list names = {tier_names, SIM_TIER_COUNT};
    if (table == NULL) {
        return true;
    }
    if (!sim_only_keys(run->context, sim_word(where), table, names)) {
        return false;
    }
    long long low = values == run->policy.seeds ? 1 : 0;
    for (size_t i = 0; i < SIM_TIER_COUNT; i++) {
        const struct json_value *value = json_get_literal(table, tier_names[i]);
        struct sim_words place = {where, text_of("."), tier_names[i]};
        if (value != NULL && !sim_integer(run->context, place, value, low)) {
            return false;
        }
        values[i] = value != NULL ? value->integer : values[i];
    }
    return true;
}

static bool load_names(struct sim_run *run, const struct json_value *table)
{
    struct sim_policy *policy = &run->policy;
    const struct json_value *target = json_get_literal(table, "target");
    const struct json_value *profiles = json_get_literal(table, "profiles");
    if (target != NULL && target->kind == JSON_STRING) {
        policy->target = target->string;
    }
    bool odd_target = target != NULL && target->kind != JSON_STRING;
    if (odd_target || (policy->target.length > 0 && !regex_fullmatch(&run->patterns.label, policy->target))) {
        return sim_fail(run->context, sim_word("[sim] target"), sim_word("must be a target label"));
    }
    if (profiles != NULL &&
        pycheck_names(run->context->arena, profiles, &run->patterns.name, &policy->profiles) != PYCHECK_NAMES_VALID) {
        return sim_fail(run->context, sim_word("[sim] profiles"), sim_word("must be a list of distinct profile names"));
    }
    return true;
}

static bool load_table(struct sim_run *run, const struct json_value *table)
{
    struct name_list keys = {sim_keys, sizeof sim_keys / sizeof sim_keys[0]};
    if (!sim_only_keys(run->context, sim_word("[sim]"), table, keys)) {
        return false;
    }
    const struct json_value *required = json_get_literal(table, "required");
    if (required != NULL && required->kind != JSON_TRUE && required->kind != JSON_FALSE) {
        return sim_fail(run->context, sim_word("[sim] required"), sim_word("must be true or false"));
    }
    run->policy.required = required != NULL && required->kind == JSON_TRUE;
    return load_names(run, table) && load_tiers(run, "[sim.seeds]", json_get_literal(table, "seeds"), run->policy.seeds) &&
           load_tiers(run, "[sim.soak_days]", json_get_literal(table, "soak_days"), run->policy.soak_days);
}

bool sim_load_policy(struct sim_run *run, const char *path, size_t extra_frames)
{
    static const struct sim_policy with_table = {false, {"", 0}, {NULL, 0}, {200, 2000}, {0, 400}, false, 0};
    static const struct sim_policy without_table = {false, {"", 0}, {NULL, 0}, {1, 1}, {0, 0}, false, 0};
    if (!grade_policy_load(run->context, (struct grade_policy_source){path, extra_frames}, &run->document)) {
        return false;
    }
    const struct json_value *table = json_get_literal(run->document, "sim");
    run->policy = table == NULL ? without_table : with_table;
    if (!load_capacity(run)) {
        return false;
    }
    if (table == NULL && run->policy.has_capacity) {
        return sim_fail(run->context, sim_word("[soak.capacity]"), sim_word("rows without a [sim] table"));
    }
    return table == NULL || load_table(run, table);
}

long long sim_soak_required(const struct sim_run *run)
{
    long long days = run->policy.soak_days[run->tier];
    return days > 0 && run->policy.capacity_days > days ? run->policy.capacity_days : days;
}

static bool declares_profile(struct sim_run *run, const struct json_member *module, bool *declares)
{
    struct applicability_row row;
    if (!applicability_declared(run->context, module->key, module->value, &row)) {
        return false;
    }
    *declares = false;
    for (size_t i = 0; i < row.declared_count; i++) {
        *declares = *declares || text_set_has(&run->policy.profiles, row.declared[i]);
    }
    return true;
}

static bool odd_label(struct sim_run *run, struct text label)
{
    struct buffer shown;
    buffer_start(&shown, run->context->arena);
    pyrepr_text(&shown, label);
    return sim_fail(run->context, sim_word("policy"), (struct sim_words){"odd module label ", buffer_text(&shown), ""});
}

static bool declared_modules(struct sim_run *run, struct text_set *declared)
{
    const struct json_value *tables = NULL;
    if (!grade_policy_module_tables(run->context, run->document, &tables)) {
        return false;
    }
    const struct json_member *modules = json_sorted_members(run->context->arena, tables);
    declared->items = arena_allocate(run->context->arena, (tables->count + 1) * sizeof *declared->items);
    declared->count = 0;
    for (size_t i = 0; i < tables->count; i++) {
        bool declares = false;
        if (!declares_profile(run, &modules[i], &declares)) {
            return false;
        }
        if (declares && !regex_fullmatch(&run->patterns.label, modules[i].key)) {
            return odd_label(run, modules[i].key);
        }
        if (declares) {
            declared->items[declared->count++] = modules[i].key;
        }
    }
    return true;
}

bool sim_profile_modules(struct sim_run *run, const struct json_value *table)
{
    struct text_set declared;
    struct text_set computed = {NULL, 0};
    run->modules.count = 0;
    if (run->policy.profiles.count == 0) {
        return true;
    }
    if (table != NULL) {
        computed = applicability_with_profiles(run->context->arena, table, &run->policy.profiles);
    }
    if (!declared_modules(run, &declared)) {
        return false;
    }
    run->modules = text_set_join(run->context->arena, &computed, &declared);
    return true;
}
