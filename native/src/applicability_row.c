#include "applicability.h"

#include "buffer.h"

static bool profile_names_of(struct judge_context *context, struct text label, const struct json_value *value, struct applicability_row *row)
{
    const struct json_value *const *items = value->kind == JSON_STRING ? &value : (const struct json_value *const *)value->items;
    size_t count = value->kind == JSON_STRING ? 1 : value->count;
    if (value->kind != JSON_STRING && value->kind != JSON_ARRAY) {
        return judge_module_error(context, label, ": profile must be a name or a list of names");
    }
    row->declared = arena_allocate(context->arena, (count + 1) * sizeof *row->declared);
    for (size_t i = 0; i < count; i++) {
        if (items[i]->kind != JSON_STRING) {
            return judge_module_error(context, label, ": profile must be a name or a list of names");
        }
        row->declared[i] = items[i]->string;
    }
    struct text_set unique;
    if (!text_set_build(context->arena, row->declared, count, &unique)) {
        return judge_module_error(context, label, ": profile has duplicates");
    }
    row->declared = unique.items;
    row->declared_count = unique.count;
    return true;
}

bool applicability_declared(struct judge_context *context, struct text label, const struct json_value *table, struct applicability_row *row)
{
    row->declared_count = 0;
    const struct json_value *value = table == NULL ? NULL : json_get_literal(table, "profile");
    return value == NULL || profile_names_of(context, label, value, row);
}

void applicability_profiles(struct arena *arena, struct applicability_row *row)
{
    struct text *all = arena_allocate(arena, (row->reasons.count + row->declared_count + 2) * sizeof *all);
    size_t count = 0;
    for (size_t i = 0; i < row->reasons.count; i++) {
        all[count++] = text_of(row->reasons.items[i].profile);
    }
    if (count == 0) {
        all[count++] = text_of("pure");
    }
    for (size_t i = 0; i < row->declared_count; i++) {
        all[count++] = row->declared[i];
    }
    struct text_set unique;
    text_set_build(arena, all, count, &unique);
    row->profiles = unique.items;
    row->profile_count = unique.count;
    row->technique_count = profiles_techniques(row->profiles, row->profile_count, row->techniques);
}

static void below_floor(struct judge_context *context, const struct applicability_row *row, const struct floor_reason *reason)
{
    struct arena *arena = context->arena;
    struct json_value *finding = judge_finding(context, "profile-below-floor", SEVERITY_ERROR);
    json_put_literal(arena, finding, "module", json_string(arena, row->label));
    json_put_literal(arena, finding, "profile", json_literal(arena, reason->profile));
    json_put_literal(arena, finding, "floor_rule", json_literal(arena, reason->rule));
    bool parser = text_is(text_of(reason->rule), "F-parser");
    json_put_literal(arena, finding, parser ? "function" : "symbol", json_string(arena, reason->detail));
}

void applicability_row_findings(struct judge_context *context, const struct applicability_row *row)
{
    struct text_set declared = {row->declared, row->declared_count};
    bool unknown = false;
    for (size_t i = 0; i < row->declared_count; i++) {
        if (!profile_is_known(row->declared[i])) {
            struct json_value *finding = judge_finding(context, "profile-unknown", SEVERITY_ERROR);
            json_put_literal(context->arena, finding, "module", json_string(context->arena, row->label));
            json_put_literal(context->arena, finding, "profile", json_string(context->arena, row->declared[i]));
            unknown = true;
        }
    }
    for (size_t i = 0; !unknown && row->declared_count > 0 && i < row->reasons.count; i++) {
        if (!text_set_has(&declared, text_of(row->reasons.items[i].profile))) {
            below_floor(context, row, &row->reasons.items[i]);
        }
    }
}

static struct json_value *texts_json(struct arena *arena, const struct text *items, size_t count)
{
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < count; i++) {
        json_append(arena, list, json_string(arena, items[i]));
    }
    return list;
}

struct json_value *applicability_row_json(struct arena *arena, const struct applicability_row *row)
{
    struct json_value *entry = json_new(arena, JSON_OBJECT);
    struct json_value *facts = json_new(arena, JSON_ARRAY);
    struct json_value *techniques = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < row->reasons.count; i++) {
        struct text triple[3] = {text_of(row->reasons.items[i].profile), text_of(row->reasons.items[i].rule), row->reasons.items[i].detail};
        json_append(arena, facts, texts_json(arena, triple, 3));
    }
    for (size_t i = 0; i < row->technique_count; i++) {
        json_append(arena, techniques, json_literal(arena, row->techniques[i]));
    }
    json_put_literal(arena, entry, "kind", json_string(arena, row->kind));
    json_put_literal(arena, entry, "facts", facts);
    json_put_literal(arena, entry, "declared", texts_json(arena, row->declared, row->declared_count));
    json_put_literal(arena, entry, "profiles", texts_json(arena, row->profiles, row->profile_count));
    json_put_literal(arena, entry, "techniques", techniques);
    return entry;
}
