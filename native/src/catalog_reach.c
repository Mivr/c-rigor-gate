#include "catalog_run.h"

#include <string.h>

struct reach_walk {
    const struct structure_set *set;
    bool *reached;
    size_t *work;
};

static size_t index_of(const struct structure_set *set, struct text label)
{
    const struct structure *found = structure_find(set, label);
    return found != NULL ? (size_t)(found - set->items) : set->count;
}

static void reach_from(struct reach_walk *walk, size_t start)
{
    size_t count = 0;
    walk->work[count++] = start;
    walk->reached[start] = true;
    while (count > 0) {
        const struct structure *module = &walk->set->items[walk->work[--count]];
        for (size_t i = 0; i < module->deps.count; i++) {
            size_t dep = index_of(walk->set, module->deps.items[i]);
            if (dep < walk->set->count && !walk->reached[dep]) {
                walk->reached[dep] = true;
                walk->work[count++] = dep;
            }
        }
    }
}

const bool *catalog_test_only(struct arena *arena, const struct structure_set *set)
{
    struct reach_walk walk = {set, arena_allocate(arena, (set->count + 1) * sizeof(bool)), arena_allocate(arena, (set->count + 1) * sizeof(size_t))};
    memset(walk.reached, 0, (set->count + 1) * sizeof(bool));
    for (size_t i = 0; i < set->count; i++) {
        if (!structure_is_test_only(&set->items[i]) && !walk.reached[i]) {
            reach_from(&walk, i);
        }
    }
    for (size_t i = 0; i < set->count; i++) {
        walk.reached[i] = !walk.reached[i] && structure_is_test_only(&set->items[i]);
    }
    return walk.reached;
}
