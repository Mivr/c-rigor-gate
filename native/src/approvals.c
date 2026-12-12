#include "approvals.h"

#include "buffer.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "pyset.h"
#include "pyvalue.h"

#include <stdlib.h>

static const char *const resolved_keys[] = {"error", "problems", "valid"};
static const char *const approval_keys[] = {"kind", "scope", "reason", "repo_sha", "stem"};
static const char malformed_prefix[] = "approvals.resolved.json: malformed approval: ";

static bool raise_message(struct judge_context *context, const char *before, const struct json_value *value)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, before);
    pystr_value(&message, value);
    return judge_internal_error(context, buffer_text(&message));
}

static bool malformed(struct judge_context *context)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, malformed_prefix);
    buffer_add_text(&message, context->failure->message);
    failure_clear(context->failure);
    return judge_internal_error(context, buffer_text(&message));
}

static bool not_text(struct judge_context *context, const char *key)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, malformed_prefix);
    buffer_add_string(&message, key);
    buffer_add_string(&message, " must be a string");
    return judge_internal_error(context, buffer_text(&message));
}

static bool read_approval(struct judge_context *context, const struct json_value *item, struct approval *approval)
{
    for (size_t i = 0; i < APPROVAL_FIELD_COUNT; i++) {
        struct json_value *value = NULL;
        if (!pyaccess_key(judge_access(context), item, approval_keys[i], &value)) {
            return malformed(context);
        }
        if (value->kind != JSON_STRING) {
            return not_text(context, approval_keys[i]);
        }
        approval->fields[i] = value;
    }
    return true;
}

static bool read_valid(struct judge_context *context, const struct json_value *document, struct approval_set *set)
{
    const struct json_value *items = NULL;
    if (!pyaccess_items(judge_access(context), json_get_literal(document, "valid"), &items)) {
        return malformed(context);
    }
    set->valid = arena_allocate(context->arena, (items->count + 1) * sizeof *set->valid);
    set->count = items->count;
    for (size_t i = 0; i < items->count; i++) {
        set->valid[i].position = i;
        if (!read_approval(context, items->items[i], &set->valid[i])) {
            return false;
        }
    }
    return true;
}

static int compare_positions(size_t first, size_t second)
{
    return (first > second) - (first < second);
}

static int compare_scope_key(const struct approval *approval, struct text kind, struct text scope)
{
    int order = text_compare(approval->fields[APPROVAL_KIND]->string, kind);
    return order != 0 ? order : text_compare(approval->fields[APPROVAL_SCOPE]->string, scope);
}

static int compare_scoped(const void *left, const void *right)
{
    const struct approval *first = *(const struct approval *const *)left;
    const struct approval *second = *(const struct approval *const *)right;
    int order = compare_scope_key(first, second->fields[APPROVAL_KIND]->string, second->fields[APPROVAL_SCOPE]->string);
    return order != 0 ? order : compare_positions(first->position, second->position);
}

static void index_by_scope(struct arena *arena, struct approval_set *set)
{
    set->by_scope = arena_allocate(arena, (set->count + 1) * sizeof *set->by_scope);
    set->scoped = 0;
    for (size_t i = 0; i < set->count; i++) {
        const struct approval *approval = &set->valid[i];
        if (approval->fields[APPROVAL_KIND]->kind == JSON_STRING && approval->fields[APPROVAL_SCOPE]->kind == JSON_STRING) {
            set->by_scope[set->scoped++] = approval;
        }
    }
    qsort(set->by_scope, set->scoped, sizeof *set->by_scope, compare_scoped);
}

bool approvals_load_resolved(struct judge_context *context, const char *path, struct approval_set *set)
{
    struct json_value *document = NULL;
    return judge_read_json(context, path, &document) && approvals_take_resolved(context, document, set);
}

static bool is_finding(const struct json_value *item)
{
    if (item->kind != JSON_OBJECT) {
        return false;
    }
    const struct json_value *rule = json_get_literal(item, "rule");
    const struct json_value *severity = json_get_literal(item, "severity");
    return rule != NULL && rule->kind == JSON_STRING && severity != NULL && severity->kind == JSON_STRING;
}

static bool read_problems(struct judge_context *context, const struct json_value *document, struct approval_set *set)
{
    const struct json_value *problems = json_get_literal(document, "problems");
    bool valid = problems->kind == JSON_ARRAY;
    for (size_t i = 0; valid && i < problems->count; i++) {
        valid = is_finding(problems->items[i]);
    }
    if (!valid) {
        return judge_internal_error(context, text_of("approvals.resolved.json: problems must be a list of findings with a rule and a severity"));
    }
    set->problems = problems;
    return true;
}

bool approvals_take_resolved(struct judge_context *context, const struct json_value *document, struct approval_set *set)
{
    struct name_list keys = {resolved_keys, 3};
    if (!pycheck_exact_keys(document, keys)) {
        return judge_internal_error(context, text_of("approvals.resolved.json: not a resolved approvals document"));
    }
    const struct json_value *error = json_get_literal(document, "error");
    if (error->kind != JSON_NULL) {
        return raise_message(context, "", error);
    }
    if (!read_valid(context, document, set)) {
        return false;
    }
    index_by_scope(context->arena, set);
    return read_problems(context, document, set);
}

const struct approval *approvals_covering(const struct approval_set *set, const char *kind, struct text scope)
{
    struct text wanted = text_of(kind);
    size_t low = 0;
    size_t high = set->scoped;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (compare_scope_key(set->by_scope[middle], wanted, scope) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    bool found = low < set->scoped && compare_scope_key(set->by_scope[low], wanted, scope) == 0;
    return found ? set->by_scope[low] : NULL;
}

void approvals_stems_start(struct arena *arena, struct approval_stems *used, size_t capacity)
{
    used->items = arena_allocate(arena, (capacity + 1) * sizeof *used->items);
    used->count = 0;
}

bool approvals_use(struct judge_context *context, struct approval_stems *used, const struct approval *approval)
{
    (void)context;
    used->items[used->count++] = approval->fields[APPROVAL_STEM];
    return true;
}

bool approvals_sorted_stems(struct judge_context *context, const struct approval_stems *used, struct json_value **list)
{
    return pyset_sorted(judge_access(context), used->items, used->count, list);
}
