#include "symbols.h"

#include "buffer.h"

#include <string.h>

struct thread_reach {
    struct text_set functions;
    struct text_set modules;
};

static struct text unversioned(struct text symbol)
{
    const char *version = memchr(symbol.bytes, '@', symbol.length);
    struct text name = {symbol.bytes, version == NULL ? symbol.length : (size_t)(version - symbol.bytes)};
    return name;
}

static struct text_set created(struct arena *arena, const struct facts *item)
{
    static const char *const creators[] = {"pthread_create", "thrd_create"};
    bool found[2] = {false, false};
    for (size_t i = 0; i < item->unit_count; i++) {
        const struct text_set *undefined = &item->units[i].undefined;
        for (size_t j = 0; j < undefined->count; j++) {
            struct text name = unversioned(undefined->items[j]);
            found[0] = found[0] || text_is(name, creators[0]);
            found[1] = found[1] || text_is(name, creators[1]);
        }
    }
    struct text names[2];
    size_t count = 0;
    for (size_t i = 0; i < 2; i++) {
        names[count] = text_of(creators[i]);
        count += found[i] ? 1 : 0;
    }
    struct text_set result;
    text_set_build(arena, names, count, &result);
    return result;
}

static bool seen_before(struct text *seen, size_t *seen_count, struct text label)
{
    for (size_t i = 0; i < *seen_count; i++) {
        if (text_equal(seen[i], label)) {
            return true;
        }
    }
    seen[(*seen_count)++] = label;
    return false;
}

static void visit(struct arena *arena, const struct facts *item, struct thread_reach *reach)
{
    struct text_set found = created(arena, item);
    if (found.count > 0) {
        struct text_set module = {(struct text *)(size_t)&item->label, 1};
        reach->functions = text_set_join(arena, &reach->functions, &found);
        reach->modules = text_set_join(arena, &reach->modules, &module);
    }
}

static size_t reach_capacity(const struct facts_set *facts)
{
    size_t total = 2;
    for (size_t i = 0; i < facts->count; i++) {
        total += facts->items[i].deps.count + 1;
    }
    return total;
}

static struct thread_reach reached(struct arena *arena, const struct facts_set *facts, struct text label)
{
    struct thread_reach reach = {{NULL, 0}, {NULL, 0}};
    size_t total = reach_capacity(facts);
    struct text *todo = arena_allocate(arena, total * sizeof *todo);
    struct text *seen = arena_allocate(arena, total * sizeof *seen);
    size_t depth = 0;
    size_t seen_count = 0;
    todo[depth++] = label;
    while (depth > 0) {
        struct text current = todo[--depth];
        const struct facts *item = facts_find(facts, current);
        if (item == NULL || seen_before(seen, &seen_count, current)) {
            continue;
        }
        visit(arena, item, &reach);
        for (size_t i = 0; i < item->deps.count; i++) {
            todo[depth++] = item->deps.items[i];
        }
    }
    return reach;
}

static bool refuse_threads(struct judge_context *context, const char *why)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "threads.json: ");
    buffer_add_string(&message, why);
    return judge_internal_error(context, buffer_text(&message));
}

static bool all_booleans(const struct json_value *declared)
{
    for (size_t i = 0; i < declared->count; i++) {
        enum json_kind kind = declared->members[i].value->kind;
        if (kind != JSON_TRUE && kind != JSON_FALSE) {
            return false;
        }
    }
    return true;
}

static const struct json_value *only_member(const struct json_value *document, const char *name)
{
    return document->kind == JSON_OBJECT && document->count == 1 ? json_get_literal(document, name) : NULL;
}

static bool declared_map(struct judge_context *context, const struct json_value *document, const struct json_value **declared)
{
    const struct json_value *error = only_member(document, "error");
    *declared = only_member(document, "declared");
    if (error != NULL && error->kind == JSON_STRING && error->string.length > 0) {
        return judge_internal_error(context, error->string);
    }
    if (*declared == NULL || (*declared)->kind != JSON_OBJECT || !all_booleans(*declared)) {
        return refuse_threads(context, "must be {\"declared\": {test label: true or false}} or {\"error\": a message}");
    }
    return true;
}

static bool declaration(struct judge_context *context, const struct json_value *declared, struct text label, bool *threads)
{
    const struct json_value *value = json_get(declared, label);
    if (value == NULL) {
        struct buffer message;
        buffer_start(&message, context->arena);
        buffer_add_string(&message, "no threads declaration for the test ");
        buffer_add_text(&message, label);
        return judge_internal_error(context, buffer_text(&message));
    }
    *threads = value->kind == JSON_TRUE;
    return true;
}

static bool test_finding(struct judge_context *context, const struct facts_set *facts, const struct json_value *declared,
                         struct text label)
{
    bool threads = false;
    if (!declaration(context, declared, label, &threads)) {
        return false;
    }
    struct thread_reach reach = reached(context->arena, facts, label);
    if (reach.functions.count > 0 && !threads) {
        struct json_value *finding = symbols_finding(context, "threads-undeclared", label);
        json_put_literal(context->arena, finding, "functions", text_set_json(context->arena, &reach.functions));
        json_put_literal(context->arena, finding, "via", text_set_json(context->arena, &reach.modules));
    } else if (threads && reach.functions.count == 0) {
        symbols_finding(context, "threads-vacuous", label);
    }
    return true;
}

bool symbols_thread_findings(struct judge_context *context, const struct facts_set *facts, const struct json_value *threads)
{
    const struct json_value *declared = NULL;
    if (!declared_map(context, threads, &declared)) {
        return false;
    }
    for (size_t i = 0; i < facts->count; i++) {
        if (text_is(facts->items[i].kind, "c_test") && !test_finding(context, facts, declared, facts->items[i].label)) {
            return false;
        }
    }
    return true;
}
