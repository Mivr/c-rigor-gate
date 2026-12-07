#include "structure_decide.h"

#include <string.h>

struct structure_linking {
    size_t *starts;
    size_t *reachers;
    size_t *filled;
};

struct link_walk {
    size_t *seen;
    size_t *work;
    size_t start;
};

static void record(struct structure_linking *linking, size_t module, size_t start)
{
    if (linking->reachers != NULL) {
        linking->reachers[linking->starts[module] + linking->filled[module]] = start;
    }
    linking->filled[module]++;
}

static size_t push_deps(const struct structure_model *model, struct link_walk *walk, size_t module, size_t count)
{
    const struct text_set *deps = &model->graded[module]->deps;
    for (size_t i = 0; i < deps->count; i++) {
        size_t dep = structure_graded_index(model, deps->items[i]);
        if (dep < model->graded_count && walk->seen[dep] != walk->start + 1) {
            walk->seen[dep] = walk->start + 1;
            walk->work[count++] = dep;
        }
    }
    return count;
}

static void reach(const struct structure_model *model, struct structure_linking *linking, struct link_walk *walk)
{
    size_t count = 0;
    walk->work[count++] = walk->start;
    walk->seen[walk->start] = walk->start + 1;
    while (count > 0) {
        size_t module = walk->work[--count];
        record(linking, module, walk->start);
        count = push_deps(model, walk, module, count);
    }
}

static void reach_all(const struct structure_model *model, struct structure_linking *linking)
{
    size_t bytes = (model->graded_count + 1) * sizeof(size_t);
    struct link_walk walk = {arena_allocate(model->arena, bytes), arena_allocate(model->arena, bytes), 0};
    memset(walk.seen, 0, bytes);
    memset(linking->filled, 0, bytes);
    for (walk.start = 0; walk.start < model->graded_count; walk.start++) {
        reach(model, linking, &walk);
    }
}

const struct structure_linking *structure_linking_build(const struct structure_model *model)
{
    size_t bytes = (model->graded_count + 1) * sizeof(size_t);
    struct structure_linking *linking = arena_allocate(model->arena, sizeof *linking);
    *linking = (struct structure_linking){arena_allocate(model->arena, bytes), NULL, arena_allocate(model->arena, bytes)};
    reach_all(model, linking);
    size_t total = 0;
    for (size_t i = 0; i < model->graded_count; i++) {
        linking->starts[i] = total;
        total += linking->filled[i];
    }
    linking->reachers = arena_allocate(model->arena, (total + 1) * sizeof *linking->reachers);
    reach_all(model, linking);
    return linking;
}

bool structure_linked(const struct structure_linking *linking, size_t left, size_t right)
{
    size_t i = 0;
    size_t j = 0;
    while (i < linking->filled[left] && j < linking->filled[right]) {
        size_t mine = linking->reachers[linking->starts[left] + i];
        size_t theirs = linking->reachers[linking->starts[right] + j];
        if (mine == theirs) {
            return true;
        }
        i += mine < theirs ? 1 : 0;
        j += mine > theirs ? 1 : 0;
    }
    return false;
}
