#include "mutants_plan.h"

#include "pyvalue.h"

#include <stdlib.h>
#include <string.h>

static bool frozen(struct pyaccess access, const struct json_value *document, const char *key, struct layout_set *set)
{
    struct json_value *value = NULL;
    if (!pyaccess_key(access, document, key, &value) || !pyvalue_hashable_items(access, value, &set->members)) {
        return false;
    }
    struct text *strings = arena_allocate(access.arena, (set->members->count + 1) * sizeof *strings);
    size_t count = 0;
    for (size_t i = 0; i < set->members->count; i++) {
        if (set->members->items[i]->kind == JSON_STRING) {
            strings[count++] = set->members->items[i]->string;
        }
    }
    text_set_build(access.arena, strings, count, &set->strings);
    return true;
}

static bool tuples(struct pyaccess access, const struct json_value *mapping, struct json_value **edges)
{
    if (mapping->kind != JSON_OBJECT) {
        return pyaccess_no_attribute(access, mapping, "items");
    }
    *edges = json_new(access.arena, JSON_OBJECT);
    for (size_t i = 0; i < mapping->count; i++) {
        const struct json_value *items = NULL;
        if (!pyaccess_items(access, mapping->members[i].value, &items)) {
            return false;
        }
        json_put(access.arena, *edges, mapping->members[i].key, (struct json_value *)(size_t)items);
    }
    return true;
}

static bool keyed_tuples(struct pyaccess access, const struct json_value *document, const char *key, struct json_value **edges)
{
    struct json_value *mapping = NULL;
    return pyaccess_key(access, document, key, &mapping) && tuples(access, mapping, edges);
}

bool mutants_plan_layout_of(struct pyaccess access, const struct json_value *document, struct layout *layout)
{
    struct json_value *links = NULL;
    if (!pyaccess_key(access, document, "links", &links) || !frozen(access, document, "libs", &layout->libs) ||
        !frozen(access, document, "binaries", &layout->binaries) || !frozen(access, document, "tests", &layout->tests) ||
        !keyed_tuples(access, document, "deps", &layout->deps) || !frozen(access, document, "external", &layout->external)) {
        return false;
    }
    layout->links = NULL;
    if (links->kind != JSON_NULL && !tuples(access, links, &layout->links)) {
        return false;
    }
    return frozen(access, document, "apart", &layout->apart) && frozen(access, document, "sourceless", &layout->sourceless);
}

struct text_set mutants_plan_mutated(struct arena *arena, const struct layout *layout, const struct text_set *listed)
{
    struct text_set found = {arena_allocate(arena, (layout->libs.strings.count + 1) * sizeof *found.items), 0};
    for (size_t i = 0; i < layout->libs.strings.count; i++) {
        struct text label = layout->libs.strings.items[i];
        if (text_set_has(listed, label) && !text_set_has(&layout->sourceless.strings, label) && !text_starts_with(label, text_of("//gate-perf:"))) {
            found.items[found.count++] = label;
        }
    }
    return found;
}

static int compare_links(const void *left, const void *right)
{
    const struct test_link *first = left;
    const struct test_link *second = right;
    int order = text_compare(first->dep, second->dep);
    return order != 0 ? order : text_compare(first->test, second->test);
}

static void unique_links(struct test_index *index)
{
    size_t kept = 0;
    qsort(index->links, index->count, sizeof *index->links, compare_links);
    for (size_t i = 0; i < index->count; i++) {
        if (kept == 0 || compare_links(&index->links[kept - 1], &index->links[i]) != 0) {
            index->links[kept++] = index->links[i];
        }
    }
    index->count = kept;
}

struct test_index mutants_plan_test_index(struct arena *arena, const struct layout *layout)
{
    size_t total = 0;
    for (size_t i = 0; i < layout->tests.strings.count; i++) {
        total += json_get(layout->deps, layout->tests.strings.items[i])->count;
    }
    struct test_index index = {arena_allocate(arena, (total + 1) * sizeof *index.links), 0};
    for (size_t i = 0; i < layout->tests.strings.count; i++) {
        const struct json_value *deps = json_get(layout->deps, layout->tests.strings.items[i]);
        for (size_t j = 0; j < deps->count; j++) {
            struct test_link link = {deps->items[j]->string, layout->tests.strings.items[i]};
            index.links[index.count] = link;
            index.count += deps->items[j]->kind == JSON_STRING ? 1 : 0;
        }
    }
    unique_links(&index);
    return index;
}

static size_t first_link(const struct test_index *index, struct text module)
{
    size_t low = 0;
    size_t high = index->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (text_compare(index->links[middle].dep, module) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

struct text_list mutants_plan_direct_tests(struct arena *arena, const struct test_index *index, struct text module)
{
    size_t start = first_link(index, module);
    size_t end = start;
    while (end < index->count && text_equal(index->links[end].dep, module)) {
        end++;
    }
    struct text_list tests = {arena_allocate(arena, (end - start + 1) * sizeof *tests.items), 0};
    for (size_t i = start; i < end; i++) {
        tests.items[tests.count++] = index->links[i].test;
    }
    return tests;
}

struct text mutants_plan_package(struct text label)
{
    const char *colon = memchr(label.bytes, ':', label.length);
    struct text package = {label.bytes, colon != NULL ? (size_t)(colon - label.bytes) : label.length};
    return package;
}

struct text_list mutants_plan_own_tests(struct arena *arena, const struct layout *layout, const struct test_index *index, struct text module)
{
    struct text_list tests = mutants_plan_direct_tests(arena, index, module);
    struct text package = mutants_plan_package(module);
    size_t kept = 0;
    for (size_t i = 0; i < tests.count; i++) {
        bool own = text_equal(mutants_plan_package(tests.items[i]), package) && !text_set_has(&layout->apart.strings, tests.items[i]);
        if (own) {
            tests.items[kept++] = tests.items[i];
        }
    }
    tests.count = kept;
    return tests;
}
