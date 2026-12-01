#include "applicability_judge.h"

#include "applicability.h"
#include "buffer.h"
#include "directory.h"
#include "json_write.h"
#include "grade_policy.h"
#include "policy_tables.h"
#include "pyvalue.h"
#include "sha256.h"

struct applicability_inputs {
    struct facts_set facts;
    struct structure_set structures;
    struct json_value *policy;
    struct third_party third;
    bool every_sourced;
    struct text_set sourced;
    struct policy_tables tables;
};

static bool load_structures(struct judge_context *context, struct structure_set *set)
{
    const char *path = NULL;
    struct directory_listing listing;
    set->count = 0;
    if (!judge_path(context, "structure", &path)) {
        return false;
    }
    if (!directory_exists(path)) {
        return true;
    }
    if (!directory_list(context->arena, path, &listing, context->failure)) {
        return false;
    }
    return listing.count == 0 || structure_load_directory(context->arena, path, set, context->failure);
}

static bool load_policy(struct judge_context *context, struct json_value **document)
{
    struct grade_policy_source source = {NULL, 1};
    return judge_path(context, "policy", &source.path) && grade_policy_load(context, source, document);
}

static void string_set(struct arena *arena, const struct json_value *items, struct text_set *set)
{
    struct text *labels = arena_allocate(arena, (items->count + 1) * sizeof *labels);
    size_t count = 0;
    for (size_t i = 0; i < items->count; i++) {
        labels[count] = items->items[i]->string;
        count += items->items[i]->kind == JSON_STRING ? 1 : 0;
    }
    text_set_build(arena, labels, count, set);
}

static bool load_sourced(struct judge_context *context, struct applicability_inputs *inputs)
{
    const char *path = NULL;
    struct json_value *plan = NULL;
    struct json_value *sourced = NULL;
    const struct json_value *items = NULL;
    if (!judge_path(context, "plan", &path) || !judge_read_json(context, path, &plan) ||
        !pyaccess_key(judge_access(context), plan, "sourced", &sourced)) {
        return false;
    }
    inputs->every_sourced = sourced->kind == JSON_NULL;
    if (inputs->every_sourced) {
        return true;
    }
    if (!pyvalue_hashable_items(judge_access(context), sourced, &items)) {
        return false;
    }
    string_set(context->arena, items, &inputs->sourced);
    return true;
}

static bool load_inputs(struct judge_context *context, struct applicability_inputs *inputs)
{
    const char *facts_path = NULL;
    const char *third_path = NULL;
    return judge_path(context, "facts", &facts_path) &&
           facts_load_directory(context->arena, facts_path, &inputs->facts, context->failure) &&
           load_structures(context, &inputs->structures) && load_policy(context, &inputs->policy) &&
           judge_path(context, "third_party", &third_path) &&
           third_party_load(context->arena, third_path, &inputs->third, context->failure) && load_sourced(context, inputs);
}

static bool graded(const struct facts *facts)
{
    bool product = facts->label.length >= 2 && facts->label.bytes[0] == '/' && facts->label.bytes[1] == '/';
    return product && (text_is(facts->kind, "c_library") || text_is(facts->kind, "c_binary") || text_is(facts->kind, "c_sim"));
}

static void structure_missing(struct judge_context *context, const struct applicability_inputs *inputs, const struct facts *facts,
                              const struct structure *structure)
{
    bool expected = inputs->every_sourced ? facts->unit_count > 0 : text_set_has(&inputs->sourced, facts->label);
    if (expected && structure == NULL) {
        struct json_value *finding = judge_finding(context, "structure-missing", SEVERITY_ERROR);
        json_put_literal(context->arena, finding, "module", json_string(context->arena, facts->label));
    }
}

static bool judge_module(struct judge_context *context, const struct applicability_inputs *inputs, const struct facts *facts,
                         struct json_value *modules)
{
    const struct structure *structure = structure_find(&inputs->structures, facts->label);
    struct applicability_row *row = arena_allocate(context->arena, sizeof *row);
    const struct json_value *table = policy_tables_find(&inputs->tables, facts->label);
    structure_missing(context, inputs, facts, structure);
    row->label = facts->label;
    row->kind = facts->kind;
    if (!applicability_declared(context, facts->label, table, row)) {
        return false;
    }
    struct floor_input floor = {facts, structure, &inputs->third};
    profiles_floor(context->arena, &floor, &row->reasons);
    applicability_profiles(context->arena, row);
    applicability_row_findings(context, row);
    json_put(context->arena, modules, facts->label, applicability_row_json(context->arena, row));
    return true;
}

static void applies_findings(struct judge_context *context, const struct json_value *modules)
{
    for (size_t i = 0; i < modules->count; i++) {
        struct json_value *finding = judge_finding(context, "applies", SEVERITY_INFO);
        const struct json_value *entry = modules->members[i].value;
        json_put_literal(context->arena, finding, "module", json_string(context->arena, modules->members[i].key));
        for (size_t j = 0; j < entry->count; j++) {
            json_put(context->arena, finding, entry->members[j].key, entry->members[j].value);
        }
    }
}

static bool write_table(struct judge_context *context, struct json_value *modules)
{
    struct arena *arena = context->arena;
    struct json_value *table = json_new(arena, JSON_OBJECT);
    struct text bytes;
    json_put_literal(arena, table, "schema", json_literal(arena, "applicability/1"));
    json_put_literal(arena, table, "modules", modules);
    if (!json_canonical_bytes(arena, table, &bytes, context->failure)) {
        return false;
    }
    struct json_value *finding = judge_finding(context, "applicability-table", SEVERITY_INFO);
    json_put_literal(arena, finding, "sha256", json_string(arena, sha256_text(arena, bytes)));
    json_put_literal(arena, finding, "modules", json_integer(arena, (long long)modules->count));
    json_put_literal(arena, context->result->metadata, "modules", json_integer(arena, (long long)modules->count));
    judge_add_output(context, "table", bytes);
    return true;
}

bool applicability_judge(struct judge_context *context)
{
    struct applicability_inputs *inputs = arena_allocate(context->arena, sizeof *inputs);
    struct json_value *modules = json_new(context->arena, JSON_OBJECT);
    if (!load_inputs(context, inputs) || !policy_tables_read(context, inputs->policy, &inputs->tables)) {
        return false;
    }
    policy_tables_obsolete(context, &inputs->tables);
    for (size_t i = 0; i < inputs->facts.count; i++) {
        const struct facts *facts = &inputs->facts.items[i];
        if (graded(facts) && !judge_module(context, inputs, facts, modules)) {
            return false;
        }
    }
    applies_findings(context, modules);
    return write_table(context, modules);
}
