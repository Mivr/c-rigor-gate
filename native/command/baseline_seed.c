#include "baseline_seed.h"

#include "json_write.h"
#include "pycheck.h"

#include <stdlib.h>

static const char header_start[] = "# The violations of check `";
static const char header_rest[] = "` this product is still allowed, with their measures (docs/baselines.md).\n"
                                  "# Written by `rigor baseline seed`. Removing an entry or lowering a measure needs nothing; adding or raising\n"
                                  "# one needs a version the human signed (an approval of kind `ratchet`, countersigned, #270).\n"
                                  "# A new signed version replaces the old approval, which is removed: the approvals name one version (#343).\n";

static int compare_seeded(const void *left, const void *right)
{
    const struct baseline_entry *first = left;
    const struct baseline_entry *second = right;
    int order = text_compare(first->key.rule, second->key.rule);
    order = order != 0 ? order : text_compare(first->key.path, second->key.path);
    order = order != 0 ? order : text_compare(first->key.symbol, second->key.symbol);
    return order != 0 ? order : json_integer_compare(second->measure, first->measure);
}

static bool same_key(const struct baseline_entry *first, const struct baseline_entry *second)
{
    return text_equal(first->key.rule, second->key.rule) && text_equal(first->key.path, second->key.path) &&
           text_equal(first->key.symbol, second->key.symbol);
}

static void keep_largest(struct arena *arena, struct baseline *entries)
{
    size_t kept = 0;
    long long found = 0;
    qsort(entries->items, entries->count, sizeof *entries->items, compare_seeded);
    for (size_t i = 0; i < entries->count; i++) {
        if (kept == 0 || !same_key(&entries->items[kept - 1], &entries->items[i])) {
            entries->items[kept++] = entries->items[i];
            found = 0;
        }
        found++;
        if (entries->items[kept - 1].counted) {
            entries->items[kept - 1].measure = json_integer(arena, found);
        }
    }
    entries->count = kept;
}

static bool refuse(struct pyaccess access, const char *before, struct text middle, const char *after)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, "baseline seed: ");
    buffer_add_string(&message, before);
    buffer_add_text(&message, middle);
    buffer_add_string(&message, after);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static struct json_value *as_error(struct arena *arena, const struct json_value *finding)
{
    static const char *const names[] = {"rule", "severity"};
    struct json_value *copy = json_new(arena, JSON_OBJECT);
    struct json_value *violation = json_get_literal(finding, "violation");
    json_put_literal(arena, copy, "rule", violation != NULL ? violation : json_new(arena, JSON_NULL));
    json_put_literal(arena, copy, "severity", json_literal(arena, "error"));
    for (size_t i = 0; i < finding->count; i++) {
        if (!pycheck_name_in(finding->members[i].key, (struct name_list){names, 2})) {
            json_put(arena, copy, finding->members[i].key, finding->members[i].value);
        }
    }
    return copy;
}

static bool take_finding(struct pyaccess access, struct text check, const struct json_value *finding, struct baseline *entries)
{
    if (finding->kind != JSON_OBJECT) {
        return refuse(access, "a finding is not an object", text_of(""), "");
    }
    const struct json_value *item = json_is_string(json_get_literal(finding, "rule"), baselines_rule) ? as_error(access.arena, finding) : finding;
    struct baseline_entry known;
    if (!json_is_string(json_get_literal(item, "severity"), "error")) {
        return true;
    }
    if (!baselines_finding_entry(access, check, item, &known)) {
        return false;
    }
    if (known.key.rule.length == 0) {
        return true;
    }
    if (known.measure == NULL && !known.counted) {
        return refuse(access, "", baselines_key_text(access.arena, &known.key), " has no measure");
    }
    known.measure = known.counted ? json_integer(access.arena, 1) : known.measure;
    entries->items[entries->count++] = known;
    return true;
}

bool baseline_seed_entries(struct pyaccess access, struct text check, const struct json_value *result, struct baseline *entries)
{
    const struct json_value *gate = json_get_literal(result, "gate");
    const struct json_value *findings = json_get_literal(result, "findings");
    if (gate == NULL || gate->kind != JSON_STRING || !text_equal(gate->string, check) || findings == NULL ||
        findings->kind != JSON_ARRAY) {
        return refuse(access, "not a result of gate ", check, "");
    }
    entries->items = arena_allocate(access.arena, (findings->count + 1) * sizeof *entries->items);
    entries->count = 0;
    for (size_t i = 0; i < findings->count; i++) {
        if (!take_finding(access, check, findings->items[i], entries)) {
            return false;
        }
    }
    keep_largest(access.arena, entries);
    return true;
}

static bool is_bare(struct text key)
{
    for (size_t i = 0; i < key.length; i++) {
        char byte = key.bytes[i];
        bool letter = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
        if (!letter && !(byte >= '0' && byte <= '9') && byte != '_' && byte != '-') {
            return false;
        }
    }
    return key.length > 0;
}

static void add_quoted(struct buffer *out, struct text key)
{
    struct failure ignored;
    failure_clear(&ignored);
    json_write_canonical(out, json_string(out->arena, key), &ignored);
}

static void add_table(struct buffer *out, const struct baseline_key *key)
{
    buffer_add_string(out, "\n[");
    buffer_add_text(out, key->rule);
    buffer_add_byte(out, '.');
    add_quoted(out, key->path);
    buffer_add_string(out, "]\n");
}

static void add_measure(struct buffer *out, const struct baseline_entry *entry)
{
    if (is_bare(entry->key.symbol)) {
        buffer_add_text(out, entry->key.symbol);
    } else {
        add_quoted(out, entry->key.symbol);
    }
    buffer_add_string(out, " = ");
    json_add_integer(out, entry->measure);
    buffer_add_byte(out, '\n');
}

bool baseline_seed_render(struct pyaccess access, struct text check, const struct baseline *entries, struct text *file)
{
    struct buffer out;
    if (!baselines_require_check(access, check)) {
        return false;
    }
    buffer_start(&out, access.arena);
    buffer_add_string(&out, header_start);
    buffer_add_text(&out, check);
    buffer_add_string(&out, header_rest);
    for (size_t i = 0; i < entries->count; i++) {
        const struct baseline_key *key = &entries->items[i].key;
        const struct baseline_key *before = i == 0 ? NULL : &entries->items[i - 1].key;
        if (before == NULL || !text_equal(before->rule, key->rule) || !text_equal(before->path, key->path)) {
            add_table(&out, key);
        }
        add_measure(&out, &entries->items[i]);
    }
    *file = buffer_text(&out);
    return true;
}
