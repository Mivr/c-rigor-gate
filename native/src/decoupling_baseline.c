#include "decoupling_run.h"

#include "regex.h"
#include "toml_file.h"

#include <stdlib.h>

const char *const decoupling_rules[DECOUPLING_RULE_COUNT] = {
    "unused-dep",     "missing-export",          "needless-export",       "unit-test-links-component",
    "unleveled-test", "library-in-test-package", "contract-has-behaviour"};

static const char baseline_key[] = "[A-Za-z0-9_.$@/:+-]+( (->|:) [A-Za-z0-9_.$@/:+-]+)?";

struct tolerated {
    const struct json_value *entries[DECOUPLING_RULE_COUNT];
};

struct ratchet {
    struct decoupling_run *run;
    const char *rule;
    size_t violations;
    size_t new_count;
    size_t stale;
};

void decoupling_violate(struct decoupling_run *run, enum decoupling_rule rule, const struct decoupling_violation *violation)
{
    struct buffer *found = &run->violations[rule];
    struct decoupling_violation added = *violation;
    added.key = violation->target;
    if (violation->separator != NULL) {
        struct buffer key;
        buffer_start(&key, run->context->arena);
        buffer_add_text(&key, violation->target);
        buffer_add_string(&key, violation->separator);
        buffer_add_text(&key, violation->other);
        buffer_trim(&key);
        added.key = buffer_text(&key);
    }
    added.order = found->length;
    buffer_add(found, (const char *)&added, sizeof added);
}

static bool is_rule(struct text name)
{
    for (size_t i = 0; i < DECOUPLING_RULE_COUNT; i++) {
        if (text_is(name, decoupling_rules[i])) {
            return true;
        }
    }
    return false;
}

static bool check_rules(struct judge_context *context, const struct json_value *document)
{
    const struct json_member *members = json_sorted_members(context->arena, document);
    struct buffer unknown;
    size_t count = 0;
    buffer_start(&unknown, context->arena);
    for (size_t i = 0; i < document->count; i++) {
        if (!is_rule(members[i].key)) {
            buffer_add_string(&unknown, count++ > 0 ? ", " : "");
            buffer_add_text(&unknown, members[i].key);
        }
    }
    return count == 0 || judge_error_joined(context, "decoupling baseline: ", "unknown rule ", buffer_text(&unknown));
}

static bool read_entries(struct judge_context *context, const struct regex *key, const struct json_value *value, const char *rule)
{
    bool valid = value->kind == JSON_ARRAY;
    for (size_t i = 0; valid && i < value->count; i++) {
        valid = value->items[i]->kind == JSON_STRING && regex_fullmatch(key, value->items[i]->string);
    }
    if (!valid) {
        return judge_error_joined(context, "decoupling baseline: ", rule, text_of(" must be a list of violation keys"));
    }
    for (size_t i = 1; i < value->count; i++) {
        if (text_compare(value->items[i - 1]->string, value->items[i]->string) >= 0) {
            return judge_error_joined(context, "decoupling baseline: ", rule, text_of(" must be sorted and without duplicates"));
        }
    }
    return true;
}

static bool load(struct judge_context *context, const char *path, size_t extra_frames, struct tolerated *tolerated)
{
    struct toml_file file = {path, "decoupling baseline", extra_frames};
    struct json_value *document = json_new(context->arena, JSON_OBJECT);
    struct regex key;
    if (path != NULL && !toml_file_load(context->arena, &file, &document, context->failure)) {
        return false;
    }
    if (!check_rules(context, document) || !regex_compile(context->arena, baseline_key, &key)) {
        return false;
    }
    for (size_t i = 0; i < DECOUPLING_RULE_COUNT; i++) {
        const struct json_value *found = json_get_literal(document, decoupling_rules[i]);
        tolerated->entries[i] = found != NULL ? found : json_new(context->arena, JSON_ARRAY);
        if (!read_entries(context, &key, tolerated->entries[i], decoupling_rules[i])) {
            return false;
        }
    }
    return true;
}

static int compare_violations(const void *left, const void *right)
{
    const struct decoupling_violation *first = left;
    const struct decoupling_violation *second = right;
    int order = text_compare(first->key, second->key);
    return order != 0 ? order : (first->order > second->order) - (first->order < second->order);
}

static size_t settle(struct buffer *found)
{
    struct decoupling_violation *items = (struct decoupling_violation *)(void *)found->bytes;
    size_t count = found->length / sizeof *items;
    size_t kept = 0;
    if (count > 0) {
        qsort(items, count, sizeof *items, compare_violations);
    }
    for (size_t i = 0; i < count; i++) {
        bool repeated = i + 1 < count && text_equal(items[i].key, items[i + 1].key);
        if (!repeated) {
            items[kept++] = items[i];
        }
    }
    return kept;
}

static void add_new(struct ratchet *ratchet, const struct decoupling_violation *violation)
{
    struct judge_context *context = ratchet->run->context;
    struct json_value *finding = judge_target_finding(context, ratchet->rule, violation->target);
    json_put_text(context->arena, finding, "entry", violation->key);
    if (violation->other_name != NULL) {
        json_put_text(context->arena, finding, violation->other_name, violation->other);
    }
    if (violation->note != NULL) {
        json_put_text(context->arena, finding, violation->note_name, text_of(violation->note));
    }
    if (ratchet->rule == decoupling_rules[DECOUPLING_BEHAVIOUR]) {
        json_put_text(context->arena, finding, "module", violation->target);
    }
    ratchet->new_count++;
}

static void add_stale(struct ratchet *ratchet, struct text key)
{
    struct judge_context *context = ratchet->run->context;
    struct json_value *finding = judge_finding(context, "stale-baseline", SEVERITY_ERROR);
    json_put_text(context->arena, finding, "list", text_of(ratchet->rule));
    json_put_text(context->arena, finding, "entry", key);
    ratchet->stale++;
}

static void compare(struct ratchet *ratchet, const struct decoupling_violation *present, const struct json_value *tolerated)
{
    size_t next = 0;
    size_t entry = 0;
    while (next < ratchet->violations || entry < tolerated->count) {
        int order = next == ratchet->violations ? 1 : entry == tolerated->count ? -1
                                                    : text_compare(present[next].key, tolerated->items[entry]->string);
        if (order < 0) {
            add_new(ratchet, &present[next]);
        } else if (order > 0) {
            add_stale(ratchet, tolerated->items[entry]->string);
        }
        next += order <= 0 ? 1 : 0;
        entry += order >= 0 ? 1 : 0;
    }
}

static struct json_value *counts_of(struct arena *arena, const struct ratchet *ratchet)
{
    struct json_value *counts = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, counts, "violations", json_integer(arena, (long long)ratchet->violations));
    json_put_literal(arena, counts, "new", json_integer(arena, (long long)ratchet->new_count));
    json_put_literal(arena, counts, "stale", json_integer(arena, (long long)ratchet->stale));
    return counts;
}

bool decoupling_judge_baseline(struct decoupling_run *run, const char *path, size_t extra_frames)
{
    struct arena *arena = run->context->arena;
    struct tolerated tolerated;
    struct json_value *rules = json_new(arena, JSON_OBJECT);
    if (!load(run->context, path, extra_frames, &tolerated)) {
        return false;
    }
    for (size_t i = 0; i < DECOUPLING_RULE_COUNT; i++) {
        struct ratchet ratchet = {run, decoupling_rules[i], settle(&run->violations[i]), 0, 0};
        compare(&ratchet, (const struct decoupling_violation *)(const void *)run->violations[i].bytes, tolerated.entries[i]);
        json_put_literal(arena, rules, decoupling_rules[i], counts_of(arena, &ratchet));
    }
    json_put_literal(arena, run->context->result->metadata, "rules", rules);
    return true;
}
