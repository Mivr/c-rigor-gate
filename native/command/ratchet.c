#include "ratchet.h"

#include "buffer.h"
#include "pycheck.h"
#include "text_set.h"

#include <math.h>
#include <stdlib.h>

struct ratcheting {
    struct judge_context *context;
    const struct ratchet_tables *tables;
    const struct approval_set *approvals;
    struct text scope_file;
    struct approval_stems used;
};

struct ratchet_key {
    struct text text;
    enum ratchet_direction direction;
    const struct json_value *before;
    const struct json_value *after;
};

static int compare_texts(const void *left, const void *right)
{
    return text_compare(*(const struct text *)left, *(const struct text *)right);
}

static const struct ratchet_leaf *table_find(const struct ratchet_table *table, struct text wanted)
{
    const struct text *found = table->count == 0 ? NULL : bsearch(&wanted, table->texts, table->count, sizeof wanted, compare_texts);
    return found == NULL ? NULL : &table->items[found - table->texts];
}

static struct json_value *key_finding(const struct ratcheting *ratcheting, const char *rule, struct text key)
{
    struct json_value *finding = judge_finding(ratcheting->context, rule, SEVERITY_ERROR);
    json_put_literal(ratcheting->context->arena, finding, "key", json_string(ratcheting->context->arena, key));
    return finding;
}

static struct text_set strings_of(struct arena *arena, const struct json_value *list, bool *unique)
{
    struct text *items = arena_allocate(arena, (list->count + 1) * sizeof *items);
    for (size_t i = 0; i < list->count; i++) {
        items[i] = list->items[i]->string;
    }
    struct text_set set;
    *unique = text_set_build(arena, items, list->count, &set);
    return set;
}

static bool is_finite_number(const struct json_value *value)
{
    return value->kind == JSON_INTEGER || (value->kind == JSON_FLOAT && isfinite(value->real));
}

static const char *value_problem(struct arena *arena, enum ratchet_direction direction, const struct json_value *value)
{
    bool unique = true;
    if (direction != RATCHET_SHRINK) {
        return is_finite_number(value) ? NULL : "not-finite-number";
    }
    if (!json_is_string_list(value)) {
        return "not-string-list";
    }
    strings_of(arena, value, &unique);
    return unique ? NULL : "duplicate-elements";
}

static bool has_bad_value(const struct ratcheting *ratcheting, const struct ratchet_key *key, const char *side)
{
    struct arena *arena = ratcheting->context->arena;
    const struct json_value *value = side[0] == 'o' ? key->before : key->after;
    const char *reason = value == NULL ? NULL : value_problem(arena, key->direction, value);
    if (reason == NULL) {
        return false;
    }
    struct json_value *finding = key_finding(ratcheting, "bad-value", key->text);
    json_put_literal(arena, finding, "side", json_literal(arena, side));
    json_put_literal(arena, finding, "reason", json_literal(arena, reason));
    return true;
}

static struct json_value *same_value(struct arena *arena, const struct json_value *value)
{
    struct json_value *copy = json_new(arena, value->kind);
    *copy = *value;
    return copy;
}

static struct json_value *added_strings(struct arena *arena, const struct ratchet_key *key)
{
    bool unique = true;
    struct text_set before = strings_of(arena, key->before, &unique);
    struct text_set after = strings_of(arena, key->after, &unique);
    struct text_set added = text_set_minus(arena, &after, &before);
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < added.count; i++) {
        json_append(arena, list, json_string(arena, added.items[i]));
    }
    return list;
}

static bool moved_wrong(struct arena *arena, const struct ratchet_key *key, struct json_value **added)
{
    if (key->direction == RATCHET_SHRINK) {
        *added = added_strings(arena, key);
        return (*added)->count > 0;
    }
    int order = pycheck_number_compare(key->after, key->before);
    return key->direction == RATCHET_DOWN ? order > 0 : order < 0;
}

static const struct approval *approval_of(const struct ratcheting *ratcheting, const struct ratchet_key *key)
{
    struct buffer scope;
    buffer_start(&scope, ratcheting->context->arena);
    buffer_add_text(&scope, ratcheting->scope_file);
    buffer_add_byte(&scope, ':');
    buffer_add_text(&scope, key->text);
    return approvals_covering(ratcheting->approvals, "ratchet", buffer_text(&scope));
}

static bool judge_move(struct ratcheting *ratcheting, const struct ratchet_key *key)
{
    struct arena *arena = ratcheting->context->arena;
    struct json_value *added = NULL;
    if (!moved_wrong(arena, key, &added)) {
        return true;
    }
    const struct approval *approval = approval_of(ratcheting, key);
    if (approval != NULL) {
        return approvals_use(ratcheting->context, &ratcheting->used, approval);
    }
    struct json_value *finding = key_finding(ratcheting, "ratchet-regressed", key->text);
    if (added != NULL) {
        json_put_literal(arena, finding, "added", added);
        return true;
    }
    json_put_literal(arena, finding, "old", same_value(arena, key->before));
    json_put_literal(arena, finding, "new", same_value(arena, key->after));
    return true;
}

static bool judge_key(struct ratcheting *ratcheting, const struct ratchet_key *key)
{
    if (key->after == NULL) {
        key_finding(ratcheting, "missing-key", key->text);
        return true;
    }
    bool bad_before = has_bad_value(ratcheting, key, "old");
    if (has_bad_value(ratcheting, key, "new") || bad_before) {
        return true;
    }
    if (key->before == NULL) {
        struct json_value *finding = judge_finding(ratcheting->context, "new-key", SEVERITY_INFO);
        json_put_literal(ratcheting->context->arena, finding, "key", json_string(ratcheting->context->arena, key->text));
        return true;
    }
    return judge_move(ratcheting, key);
}

static bool judge_keys(struct ratcheting *ratcheting)
{
    const struct ratchet_table *spec = &ratcheting->tables->spec;
    for (size_t i = 0; i < spec->count; i++) {
        const struct ratchet_leaf *before = table_find(&ratcheting->tables->before, spec->texts[i]);
        const struct ratchet_leaf *after = table_find(&ratcheting->tables->after, spec->texts[i]);
        struct ratchet_key key = {spec->texts[i], spec->items[i].direction, before == NULL ? NULL : before->value,
                                  after == NULL ? NULL : after->value};
        if (!judge_key(ratcheting, &key)) {
            return false;
        }
    }
    return true;
}

static void add_unspecified(const struct ratcheting *ratcheting)
{
    const struct ratchet_table *after = &ratcheting->tables->after;
    for (size_t i = 0; i < after->count; i++) {
        if (table_find(&ratcheting->tables->spec, after->texts[i]) == NULL) {
            key_finding(ratcheting, "unspecified-key", after->texts[i]);
        }
    }
}

bool ratchet_judge(struct judge_context *context, const struct ratchet_tables *tables, struct text scope_file, const struct approval_set *approvals)
{
    struct ratcheting ratcheting = {.context = context, .tables = tables, .approvals = approvals, .scope_file = scope_file};
    struct json_value *used = NULL;
    approvals_stems_start(context->arena, &ratcheting.used, tables->spec.count);
    for (size_t i = 0; i < approvals->problems->count; i++) {
        json_append(context->arena, context->result->findings, approvals->problems->items[i]);
    }
    if (!judge_keys(&ratcheting)) {
        return false;
    }
    add_unspecified(&ratcheting);
    if (!approvals_sorted_stems(context, &ratcheting.used, &used)) {
        return false;
    }
    json_put_literal(context->arena, context->result->metadata, "approvals_used", used);
    json_put_literal(context->arena, context->result->metadata, "scope_file", json_string(context->arena, scope_file));
    return true;
}
