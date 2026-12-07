#include "catalog_run.h"

#include "buffer.h"

#include <stdint.h>
#include <stdlib.h>

struct named {
    struct text name;
    size_t index;
};

struct comparing {
    struct catalog_run *run;
    const struct catalog_sides *sides;
    const struct json_value *entries;
    struct named *names;
};

static struct text entry_text(const struct json_value *entry, const char *key)
{
    const struct json_value *value = json_get_literal(entry, key);
    return value != NULL && value->kind == JSON_STRING ? value->string : text_of("");
}

static int compare_named(const void *left, const void *right)
{
    const struct named *first = left;
    const struct named *second = right;
    int order = text_compare(first->name, second->name);
    return order != 0 ? order : (first->index > second->index) - (first->index < second->index);
}

static size_t find_name(const struct comparing *comparing, struct text name)
{
    size_t low = 0;
    size_t high = comparing->entries->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (text_compare(comparing->names[middle].name, name) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    bool found = low < comparing->entries->count && text_equal(comparing->names[low].name, name);
    return found ? comparing->names[low].index : SIZE_MAX;
}

static struct json_value *entry_finding(struct comparing *comparing, const char *rule, size_t index, struct text name)
{
    struct arena *arena = comparing->run->context->arena;
    struct json_value *finding = catalog_judge_finding(comparing->run, rule, SEVERITY_ERROR, comparing->sides->item->name);
    json_put_literal(arena, finding, "index", json_integer(arena, (long long)index));
    json_put_literal(arena, finding, "entry", json_string(arena, name));
    return finding;
}

static void compare_kinds(struct comparing *comparing, size_t index, struct text name)
{
    static const char *const kinds[] = {"border", "use"};
    struct arena *arena = comparing->run->context->arena;
    const struct json_value *base = comparing->sides->base_entries->items[index];
    for (size_t i = 0; i < sizeof kinds / sizeof *kinds; i++) {
        struct text before = entry_text(base, kinds[i]);
        struct text now = entry_text(comparing->entries->items[index], kinds[i]);
        if (text_equal(before, now)) {
            continue;
        }
        struct json_value *finding = entry_finding(comparing, "entry-changed", index, name);
        json_put_literal(arena, finding, "field", json_literal(arena, kinds[i]));
        json_put_literal(arena, finding, "base_value", json_string(arena, before));
        json_put_literal(arena, finding, "value", json_string(arena, now));
    }
}

static void compare_same_entry(struct comparing *comparing, size_t index, struct text name)
{
    struct arena *arena = comparing->run->context->arena;
    const struct catalog_lock_entry *base = &comparing->sides->base.entries[index];
    struct text hash = entry_text(comparing->entries->items[index], "hash");
    if (text_equal(hash, base->hash)) {
        compare_kinds(comparing, index, name);
        catalog_ranges_compare(comparing->run, comparing->sides, index);
        return;
    }
    struct json_value *finding = entry_finding(comparing, "entry-changed", index, name);
    json_put_literal(arena, finding, "base_hash", json_string(arena, base->hash));
    json_put_literal(arena, finding, "hash", json_string(arena, hash));
}

static void compare_base_entry(struct comparing *comparing, size_t index)
{
    struct arena *arena = comparing->run->context->arena;
    const struct catalog_lock_entry *base = &comparing->sides->base.entries[index];
    const struct json_value *entries = comparing->entries;
    struct text name = index < entries->count ? entry_text(entries->items[index], "name") : text_of("");
    if (text_equal(name, base->name)) {
        compare_same_entry(comparing, index, name);
        return;
    }
    size_t moved = find_name(comparing, base->name);
    struct json_value *finding = entry_finding(comparing, moved == SIZE_MAX ? "entry-removed" : "entry-reordered", index, base->name);
    if (moved != SIZE_MAX) {
        json_put_literal(arena, finding, "moved_to", json_integer(arena, (long long)moved));
        return;
    }
    json_put_literal(arena, finding, "reused_by", index < entries->count ? json_string(arena, name) : json_new(arena, JSON_NULL));
}

static void compare_with_base(struct comparing *comparing)
{
    const struct catalog_sides *sides = comparing->sides;
    size_t count = comparing->entries->count;
    comparing->names = arena_allocate(comparing->run->context->arena, (count + 1) * sizeof *comparing->names);
    for (size_t i = 0; i < count; i++) {
        comparing->names[i] = (struct named){entry_text(comparing->entries->items[i], "name"), i};
    }
    if (count > 1) {
        qsort(comparing->names, count, sizeof *comparing->names, compare_named);
    }
    size_t limit = sides->scan_clean || sides->hashed > sides->base.count ? sides->base.count : sides->hashed;
    for (size_t i = 0; i < limit; i++) {
        compare_base_entry(comparing, i);
    }
}

static size_t first_other_line(struct text left, struct text right, size_t *offset)
{
    size_t line = 1;
    size_t start = 0;
    for (size_t i = 0; i < left.length && i < right.length && left.bytes[i] == right.bytes[i]; i++) {
        line += left.bytes[i] == '\n' ? 1 : 0;
        start = left.bytes[i] == '\n' ? i + 1 : start;
    }
    *offset = start;
    return line;
}

static void stale(struct comparing *comparing, struct text detail, struct text expected)
{
    struct arena *arena = comparing->run->context->arena;
    struct json_value *finding = catalog_judge_finding(comparing->run, "lock-stale", SEVERITY_ERROR, comparing->sides->item->name);
    json_put_literal(arena, finding, "lock", json_string(arena, comparing->sides->item->lock));
    json_put_literal(arena, finding, "detail", json_string(arena, detail));
    json_put_literal(arena, finding, "expected", expected.bytes == NULL ? json_new(arena, JSON_NULL) : json_string(arena, expected));
}

static struct text line_at(struct text text, size_t start)
{
    size_t end = start;
    while (end < text.length && text.bytes[end] != '\n') {
        end++;
    }
    return start < text.length ? (struct text){text.bytes + start, end - start} : (struct text){NULL, 0};
}

static void report_stale(struct comparing *comparing, struct text expected)
{
    const struct catalog_sides *sides = comparing->sides;
    if (!sides->has_head) {
        stale(comparing, sides->head_problem, (struct text){NULL, 0});
        return;
    }
    size_t start = 0;
    size_t line = first_other_line(sides->head_bytes, expected, &start);
    struct buffer detail;
    buffer_start(&detail, comparing->run->context->arena);
    buffer_add_string(&detail, "the lock is not the lock of the scan at line ");
    buffer_add_unsigned(&detail, line);
    stale(comparing, buffer_text(&detail), line_at(expected, start));
}

static bool check_stale(struct comparing *comparing)
{
    struct arena *arena = comparing->run->context->arena;
    const struct catalog_sides *sides = comparing->sides;
    struct catalog_lock lock;
    struct text problem = {"", 0};
    if (!catalog_lock_of_scan(arena, sides->scan, &lock, &problem)) {
        return catalog_refuse(comparing->run->context, "the scan has no lock: ", sides->item->name);
    }
    struct text expected = catalog_lock_text(arena, &lock);
    if (!sides->has_head || !text_equal(sides->head_bytes, expected)) {
        report_stale(comparing, expected);
    }
    return true;
}

static const char *extension_problem(const struct catalog_lock *head, const struct catalog_lock *base)
{
    if (!text_equal(head->name, base->name) || !text_equal(head->scope, base->scope)) {
        return "the first line is not the base's";
    }
    if (head->count < base->count) {
        return "the lock has fewer entries than the base";
    }
    for (size_t i = 0; i < base->count; i++) {
        if (!text_equal(head->entries[i].name, base->entries[i].name) || !text_equal(head->entries[i].hash, base->entries[i].hash)) {
            return "an entry of the base is not the same";
        }
    }
    return NULL;
}

static void check_extension(struct comparing *comparing)
{
    struct arena *arena = comparing->run->context->arena;
    const struct catalog_sides *sides = comparing->sides;
    const char *problem = sides->has_head && sides->has_base ? extension_problem(&sides->head, &sides->base) : NULL;
    if (problem == NULL) {
        return;
    }
    struct json_value *finding = catalog_judge_finding(comparing->run, "lock-not-extending-base", SEVERITY_ERROR, sides->item->name);
    json_put_literal(arena, finding, "lock", json_string(arena, sides->item->lock));
    json_put_literal(arena, finding, "detail", json_literal(arena, problem));
    json_put_literal(arena, finding, "base_length", json_integer(arena, (long long)sides->base.count));
}

bool catalog_compare(struct catalog_run *run, const struct catalog_sides *sides, bool trusted)
{
    struct comparing comparing = {run, sides, json_get_literal(sides->scan, "entries"), NULL};
    if (trusted && sides->has_base) {
        compare_with_base(&comparing);
    }
    if (trusted && sides->scan_clean && !check_stale(&comparing)) {
        return false;
    }
    check_extension(&comparing);
    return true;
}
