#include "catalog_run.h"

#include <stdlib.h>

struct definition {
    struct text file;
    struct text object;
};

static int compare_definitions(const void *left, const void *right)
{
    const struct definition *first = left;
    const struct definition *second = right;
    int order = text_compare(first->file, second->file);
    return order != 0 ? order : text_compare(first->object, second->object);
}

static size_t add_unit(struct definition *items, size_t count, const struct structure_unit *unit)
{
    for (size_t i = 0; i < unit->catalogs.count; i++) {
        items[count].file = unit->catalogs.items[i].file;
        items[count].object = unit->catalogs.items[i].name;
        count++;
    }
    return count;
}

static size_t definition_count(const struct structure_set *structures)
{
    size_t count = 0;
    for (size_t i = 0; i < structures->count; i++) {
        for (size_t j = 0; j < structures->items[i].unit_count; j++) {
            count += structures->items[i].units[j].catalogs.count;
        }
    }
    return count;
}

static size_t unique_definitions(struct definition *items, size_t count)
{
    size_t kept = 0;
    if (count > 1) {
        qsort(items, count, sizeof *items, compare_definitions);
    }
    for (size_t i = 0; i < count; i++) {
        if (kept == 0 || compare_definitions(&items[kept - 1], &items[i]) != 0) {
            items[kept++] = items[i];
        }
    }
    return kept;
}

static size_t every_definition(const struct catalog_run *run, struct definition **items)
{
    size_t count = 0;
    *items = arena_allocate(run->context->arena, (definition_count(&run->structures) + 1) * sizeof **items);
    for (size_t i = 0; i < run->structures.count; i++) {
        const struct structure *module = &run->structures.items[i];
        for (size_t j = 0; !structure_is_test_only(module) && j < module->unit_count; j++) {
            count = add_unit(*items, count, &module->units[j]);
        }
    }
    return unique_definitions(*items, count);
}

static bool is_listed(const struct catalog_list *list, struct text path)
{
    for (size_t i = 0; i < list->count; i++) {
        if (text_equal(list->items[i].source, path)) {
            return true;
        }
    }
    return false;
}

static size_t count_in(const struct definition *items, size_t count, struct text file)
{
    size_t found = 0;
    for (size_t i = 0; i < count; i++) {
        found += text_equal(items[i].file, file) ? 1 : 0;
    }
    return found;
}

static void report(struct catalog_run *run, const struct definition *definition)
{
    struct arena *arena = run->context->arena;
    struct json_value *finding = judge_finding(run->context, "catalog-unlisted", SEVERITY_ERROR);
    json_put_literal(arena, finding, "path", json_string(arena, definition->file));
    json_put_literal(arena, finding, "object", json_string(arena, definition->object));
}

bool catalog_unlisted(struct catalog_run *run)
{
    struct definition *items = NULL;
    size_t count = every_definition(run, &items);
    for (size_t i = 0; i < count; i++) {
        if (!is_listed(&run->list, items[i].file) || count_in(items, count, items[i].file) > 1) {
            report(run, &items[i]);
        }
    }
    return true;
}
