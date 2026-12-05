#include "catalog_run.h"

struct scan_range {
    bool record;
    struct text field;
    struct text low;
    struct text high;
};

static struct text member_text(const struct json_value *object, const char *key)
{
    const struct json_value *value = json_get_literal(object, key);
    return value != NULL && value->kind == JSON_STRING ? value->string : text_of("");
}

static const struct catalog_lock_range *base_range(const struct catalog_lock_entry *base, const struct scan_range *range)
{
    for (size_t i = 0; i < base->range_count; i++) {
        if (base->ranges[i].record == range->record && text_equal(base->ranges[i].field, range->field)) {
            return &base->ranges[i];
        }
    }
    return NULL;
}

static void tightened(struct catalog_run *run, const struct catalog_sides *sides, size_t index, const struct scan_range *range)
{
    struct arena *arena = run->context->arena;
    struct json_value *finding = catalog_judge_finding(run, "range-tightened", SEVERITY_ERROR, sides->item->name);
    json_put_literal(arena, finding, "index", json_integer(arena, (long long)index));
    json_put_literal(arena, finding, "entry", json_string(arena, sides->base.entries[index].name));
    json_put_literal(arena, finding, "part", json_literal(arena, range->record ? "record" : "field"));
    json_put_literal(arena, finding, "field", json_string(arena, range->field));
    json_put_literal(arena, finding, "low", json_string(arena, range->low));
    json_put_literal(arena, finding, "high", json_string(arena, range->high));
}

static bool is_narrower(const struct catalog_lock_range *before, const struct scan_range *range)
{
    return before == NULL || catalog_signed_compare(range->low, before->low) > 0 || catalog_signed_compare(range->high, before->high) < 0;
}

void catalog_ranges_compare(struct catalog_run *run, const struct catalog_sides *sides, size_t index)
{
    const struct json_value *entry = json_get_literal(sides->scan, "entries")->items[index];
    const struct json_value *ranges = json_get_literal(entry, "ranges");
    for (size_t i = 0; ranges != NULL && ranges->kind == JSON_ARRAY && i < ranges->count; i++) {
        const struct json_value *item = ranges->items[i];
        struct scan_range range = {text_is(member_text(item, "part"), "record"), member_text(item, "field"), member_text(item, "low"),
                                   member_text(item, "high")};
        if (is_narrower(base_range(&sides->base.entries[index], &range), &range)) {
            tightened(run, sides, index, &range);
        }
    }
}
