#include "pyvalue.h"

#include "buffer.h"
#include "pycheck.h"

#include <string.h>

enum { SHORT_LIST = 64 };

struct sort_run {
    struct json_value **items;
    size_t count;
};

static bool refuse_order(struct pyaccess access, const struct json_value *left, const struct json_value *right)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, "'<' not supported between instances of '");
    buffer_add_string(&message, json_type_name(left));
    buffer_add_string(&message, "' and '");
    buffer_add_string(&message, json_type_name(right));
    buffer_add_byte(&message, '\'');
    return pyaccess_raise(access, "TypeError", buffer_text(&message));
}

static bool pyvalue_less(struct pyaccess access, const struct json_value *left, const struct json_value *right, bool *less);

static bool lists_less(struct pyaccess access, const struct json_value *left, const struct json_value *right, bool *less)
{
    size_t shared = left->count < right->count ? left->count : right->count;
    for (size_t i = 0; i < shared; i++) {
        if (left->items[i]->kind == JSON_INTEGER && right->items[i]->kind == JSON_INTEGER) {
            int order = json_integer_compare(left->items[i], right->items[i]);
            if (order != 0) {
                *less = order < 0;
                return true;
            }
            continue;
        }
        if (!pyvalue_equal(left->items[i], right->items[i])) {
            return pyvalue_less(access, left->items[i], right->items[i], less);
        }
    }
    *less = left->count < right->count;
    return true;
}

static bool pyvalue_less(struct pyaccess access, const struct json_value *left, const struct json_value *right, bool *less)
{
    if (left->kind == JSON_STRING && right->kind == JSON_STRING) {
        *less = text_compare(left->string, right->string) < 0;
        return true;
    }
    if (pyvalue_is_number(left) && pyvalue_is_number(right)) {
        *less = pycheck_number_compare(left, right) < 0;
        return true;
    }
    if (left->kind == JSON_ARRAY && right->kind == JSON_ARRAY) {
        return lists_less(access, left, right, less);
    }
    return refuse_order(access, left, right);
}

static void reverse(struct json_value **items, size_t count)
{
    for (size_t i = 0; i < count / 2; i++) {
        struct json_value *kept = items[i];
        items[i] = items[count - 1 - i];
        items[count - 1 - i] = kept;
    }
}

static bool count_run(struct pyaccess access, struct json_value **items, size_t count, size_t *run)
{
    bool less = false;
    *run = count;
    if (count < 2 || !pyvalue_less(access, items[1], items[0], &less)) {
        return count < 2;
    }
    bool descending = less;
    for (*run = 2; *run < count; (*run)++) {
        if (!pyvalue_less(access, items[*run], items[*run - 1], &less)) {
            return false;
        }
        if (less != descending) {
            break;
        }
    }
    if (descending) {
        reverse(items, *run);
    }
    return true;
}

static bool insert_sorted(struct pyaccess access, struct json_value **items, size_t start)
{
    struct json_value *pivot = items[start];
    size_t low = 0;
    size_t high = start;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        bool less = false;
        if (!pyvalue_less(access, pivot, items[middle], &less)) {
            return false;
        }
        low = less ? low : middle + 1;
        high = less ? middle : high;
    }
    memmove(items + low + 1, items + low, (start - low) * sizeof *items);
    items[low] = pivot;
    return true;
}

static size_t shortest_run(size_t count)
{
    size_t dropped = 0;
    while (count >= SHORT_LIST) {
        dropped |= count & 1;
        count >>= 1;
    }
    return count + dropped;
}

static bool next_run(struct pyaccess access, struct sort_run rest, size_t shortest, size_t *run)
{
    if (!count_run(access, rest.items, rest.count, run)) {
        return false;
    }
    size_t wanted = rest.count < shortest ? rest.count : shortest;
    for (size_t start = *run; start < wanted; start++) {
        if (!insert_sorted(access, rest.items, start)) {
            return false;
        }
    }
    *run = *run < wanted ? wanted : *run;
    return true;
}

static bool merge(struct pyaccess access, struct sort_run left, struct sort_run right, struct json_value **out)
{
    size_t first = 0;
    size_t second = 0;
    while (first < left.count && second < right.count) {
        bool less = false;
        if (!pyvalue_less(access, right.items[second], left.items[first], &less)) {
            return false;
        }
        *out++ = less ? right.items[second++] : left.items[first++];
    }
    for (; first < left.count; first++) {
        *out++ = left.items[first];
    }
    for (; second < right.count; second++) {
        *out++ = right.items[second];
    }
    return true;
}

static bool merge_pairs(struct pyaccess access, struct sort_run *runs, size_t *count, struct json_value **out)
{
    size_t kept = 0;
    for (size_t i = 0; i < *count; i += 2) {
        struct sort_run none = {NULL, 0};
        struct sort_run right = i + 1 < *count ? runs[i + 1] : none;
        struct sort_run merged = {out, runs[i].count + right.count};
        if (!merge(access, runs[i], right, out)) {
            return false;
        }
        out += merged.count;
        runs[kept++] = merged;
    }
    *count = kept;
    return true;
}

static bool merge_runs(struct pyaccess access, struct sort_run *runs, size_t count, struct sort_run whole)
{
    struct json_value **spare = arena_allocate(access.arena, whole.count * sizeof *spare);
    struct json_value **from = whole.items;
    struct json_value **into = spare;
    while (count > 1) {
        if (!merge_pairs(access, runs, &count, into)) {
            return false;
        }
        struct json_value **kept = from;
        from = into;
        into = kept;
    }
    if (from != whole.items) {
        memcpy(whole.items, from, whole.count * sizeof *from);
    }
    return true;
}

bool pyvalue_sort(struct pyaccess access, struct json_value **items, size_t count)
{
    size_t shortest = shortest_run(count);
    struct sort_run *runs = count < SHORT_LIST ? NULL : arena_allocate(access.arena, (count / 2 + 1) * sizeof *runs);
    size_t found = 0;
    for (size_t start = 0; start < count;) {
        struct sort_run run = {items + start, count - start};
        if (!next_run(access, run, shortest, &run.count)) {
            return false;
        }
        start += run.count;
        if (runs != NULL) {
            runs[found++] = run;
        }
    }
    return runs == NULL || merge_runs(access, runs, found, (struct sort_run){items, count});
}
