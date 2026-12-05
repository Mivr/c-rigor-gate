#include "symbols.h"

#include "buffer.h"
#include "json_read_number.h"
#include "pycheck.h"

#include <string.h>

struct link_closure {
    struct facts_list products;
    struct facts_list libraries;
};

static struct text digits_of(struct arena *arena, const struct json_value *number)
{
    if (number->digits.length > 0) {
        return number->digits;
    }
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_signed(&out, number->integer);
    return buffer_text(&out);
}

static struct text add_decimal(struct arena *arena, struct text left, struct text right)
{
    size_t length = (left.length > right.length ? left.length : right.length) + 1;
    char *sum = arena_allocate(arena, length + 1);
    unsigned carry = 0;
    for (size_t i = 0; i < length; i++) {
        unsigned first = i < left.length ? (unsigned)(left.bytes[left.length - 1 - i] - '0') : 0;
        unsigned second = i < right.length ? (unsigned)(right.bytes[right.length - 1 - i] - '0') : 0;
        unsigned digit = first + second + carry;
        sum[length - 1 - i] = (char)('0' + digit % 10);
        carry = digit / 10;
    }
    size_t start = 0;
    while (start + 1 < length && sum[start] == '0') {
        start++;
    }
    struct text result = {sum + start, length - start};
    return result;
}

static struct text unit_writable_bytes(struct arena *arena, const struct facts_unit *unit, struct text total)
{
    for (size_t i = 0; i < unit->data_count; i++) {
        if (!text_is(unit->data[i].section, "ro")) {
            total = add_decimal(arena, total, digits_of(arena, unit->data[i].size));
        }
    }
    return total;
}

static struct text writable_bytes(struct arena *arena, const struct facts_list *items, struct text total)
{
    for (size_t i = 0; i < items->count; i++) {
        for (size_t j = 0; j < items->items[i]->unit_count; j++) {
            total = unit_writable_bytes(arena, &items->items[i]->units[j], total);
        }
    }
    return total;
}

static bool listed(const struct facts_list *list, const struct facts *item)
{
    for (size_t i = 0; i < list->count; i++) {
        if (list->items[i] == item) {
            return true;
        }
    }
    return false;
}

static void visit(const struct facts_split *split, struct link_closure *closure, struct text *stack, size_t *depth)
{
    struct text current = stack[--*depth];
    const struct facts *library = facts_list_find(&split->libraries, current);
    const struct facts *product = facts_list_find(&split->products, current);
    if (library != NULL && !listed(&closure->libraries, library)) {
        closure->libraries.items[closure->libraries.count++] = library;
    }
    if (library != NULL || product == NULL || listed(&closure->products, product)) {
        return;
    }
    closure->products.items[closure->products.count++] = product;
    for (size_t i = 0; i < product->deps.count; i++) {
        stack[(*depth)++] = product->deps.items[i];
    }
}

static void link(struct arena *arena, const struct facts_split *split, const struct facts *binary, struct link_closure *closure)
{
    size_t total = 2;
    for (size_t i = 0; i < split->products.count; i++) {
        total += split->products.items[i]->deps.count;
    }
    struct text *stack = arena_allocate(arena, total * sizeof *stack);
    closure->products.items = arena_allocate(arena, (split->products.count + 1) * sizeof *closure->products.items);
    closure->libraries.items = arena_allocate(arena, (split->libraries.count + 1) * sizeof *closure->libraries.items);
    closure->products.count = 0;
    closure->libraries.count = 0;
    size_t depth = 0;
    stack[depth++] = binary->label;
    while (depth > 0) {
        visit(split, closure, stack, &depth);
    }
}

static bool measured(const struct facts *library)
{
    for (size_t i = 0; i < library->unit_count; i++) {
        if (library->units[i].data_count > 0) {
            return true;
        }
    }
    return false;
}

static struct json_value *unmeasured(struct arena *arena, const struct facts_list *libraries)
{
    struct text *names = arena_allocate(arena, (libraries->count + 1) * sizeof *names);
    size_t count = 0;
    for (size_t i = 0; i < libraries->count; i++) {
        if (!measured(libraries->items[i])) {
            names[count++] = libraries->items[i]->label;
        }
    }
    text_sort(names, count);
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < count; i++) {
        json_append(arena, list, json_string(arena, names[i]));
    }
    return list;
}

static struct json_value *totals(struct arena *arena, const struct facts_split *split, const struct facts *binary)
{
    struct link_closure closure;
    link(arena, split, binary, &closure);
    struct text product = writable_bytes(arena, &closure.products, text_of("0"));
    struct text external = writable_bytes(arena, &closure.libraries, text_of("0"));
    struct json_value *entry = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, entry, "product", json_integer_from_digits(arena, product));
    json_put_literal(arena, entry, "third_party", json_integer_from_digits(arena, external));
    json_put_literal(arena, entry, "total", json_integer_from_digits(arena, add_decimal(arena, product, external)));
    json_put_literal(arena, entry, "unmeasured", unmeasured(arena, &closure.libraries));
    return entry;
}

static const struct json_value *budget_of(const struct policy *policy, struct text label)
{
    for (size_t i = 0; i < policy->ram_budget.count; i++) {
        if (text_equal(policy->ram_budget.items[i].label, label)) {
            return policy->ram_budget.items[i].value;
        }
    }
    return NULL;
}

static void budget_finding(struct judge_context *context, const struct policy *policy, struct text label, struct json_value *total)
{
    const struct json_value *budget = budget_of(policy, label);
    if (!policy->has_ram_budget || (budget != NULL && json_integer_compare(total, budget) <= 0)) {
        return;
    }
    struct json_value *finding = symbols_finding(context, budget == NULL ? "ram-unbudgeted" : "ram-over-budget", label);
    json_put_literal(context->arena, finding, "bytes", total);
    if (budget != NULL) {
        json_put_literal(context->arena, finding, "max_bytes", (struct json_value *)(size_t)budget);
    }
}

bool symbols_ram_findings(struct judge_context *context, const struct facts_split *split, const struct policy *policy)
{
    struct json_value *ram = json_new(context->arena, JSON_OBJECT);
    for (size_t i = 0; i < split->products.count; i++) {
        const struct facts *item = split->products.items[i];
        if (!text_is(item->kind, "c_binary")) {
            continue;
        }
        struct json_value *entry = totals(context->arena, split, item);
        json_put(context->arena, ram, item->label, entry);
        budget_finding(context, policy, item->label, json_get_literal(entry, "total"));
    }
    json_put_literal(context->arena, context->result->metadata, "ram", ram);
    return true;
}
