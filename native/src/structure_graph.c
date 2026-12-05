#include "structure_model.h"

#include <stdlib.h>
#include <string.h>

static const size_t missing = (size_t)-1;

static int compare_pieces(struct text handle, const struct text *pieces, size_t count)
{
    size_t offset = 0;
    for (size_t i = 0; i < count; i++) {
        size_t rest = handle.length - offset;
        size_t shared = rest < pieces[i].length ? rest : pieces[i].length;
        int order = shared == 0 ? 0 : memcmp(handle.bytes + offset, pieces[i].bytes, shared);
        if (order != 0 || shared < pieces[i].length) {
            return order != 0 ? order : -1;
        }
        offset += shared;
    }
    return offset < handle.length ? 1 : 0;
}

static size_t find_node(const struct structure_model *model, const struct text *pieces, size_t count)
{
    size_t low = 0;
    size_t high = model->node_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = compare_pieces(model->nodes[middle].handle, pieces, count);
        if (order == 0) {
            return middle;
        }
        low = order < 0 ? middle + 1 : low;
        high = order < 0 ? high : middle;
    }
    return missing;
}

size_t structure_node_of(const struct structure_model *model, struct text key, size_t module)
{
    const struct structure *structure = model->graded[module];
    struct text pieces[3] = {key, {"@", 1}, structure->label};
    return find_node(model, pieces, structure_is_binary(structure) ? 3 : 1);
}

static size_t first_key(const struct structure_model *model, struct text target)
{
    size_t low = 0;
    size_t high = model->key_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (text_compare(model->keys[middle].key, target) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

struct structure_resolved structure_resolve(const struct structure_model *model, struct text target, size_t module)
{
    struct structure_resolved resolved = {structure_node_of(model, target, module), NULL, 1};
    if (resolved.node == missing) {
        resolved.node = find_node(model, &target, 1);
    }
    if (resolved.node != missing) {
        return resolved;
    }
    size_t first = first_key(model, target);
    size_t end = first;
    while (end < model->key_count && text_equal(model->keys[end].key, target)) {
        end++;
    }
    resolved.keys = model->keys + first;
    resolved.count = end - first;
    return resolved;
}

size_t structure_resolved_at(const struct structure_resolved *resolved, size_t index)
{
    return resolved->keys == NULL ? resolved->node : resolved->keys[index].node;
}

static size_t add_resolved(const struct structure_resolved *resolved, size_t *out, size_t count)
{
    for (size_t i = 0; out != NULL && i < resolved->count; i++) {
        out[count + i] = structure_resolved_at(resolved, i);
    }
    return count + resolved->count;
}

static size_t node_targets(const struct structure_model *model, size_t node, size_t *out)
{
    const struct structure_node *entry = &model->nodes[node];
    size_t count = 0;
    for (size_t i = 0; i < entry->module_count; i++) {
        for (size_t j = 0; j < entry->func->call_count; j++) {
            struct structure_resolved resolved = structure_resolve(model, entry->func->calls[j].target, entry->modules[i]);
            count = add_resolved(&resolved, out, count);
        }
    }
    return count;
}

static int compare_sizes(const void *left, const void *right)
{
    size_t first = *(const size_t *)left;
    size_t second = *(const size_t *)right;
    return (first > second) - (first < second);
}

void structure_build_graph(struct structure_model *model)
{
    size_t total = 0;
    for (size_t i = 0; i < model->node_count; i++) {
        total += node_targets(model, i, NULL);
    }
    model->graph.starts = arena_allocate(model->arena, (model->node_count + 1) * sizeof *model->graph.starts);
    model->graph.edges = arena_allocate(model->arena, (total + 1) * sizeof *model->graph.edges);
    size_t written = 0;
    for (size_t i = 0; i < model->node_count; i++) {
        size_t *mine = model->graph.edges + written;
        size_t count = node_targets(model, i, mine);
        qsort(mine, count, sizeof *mine, compare_sizes);
        model->graph.starts[i] = written;
        for (size_t j = 0; j < count; j++) {
            if (j == 0 || mine[j] != mine[j - 1]) {
                model->graph.edges[written++] = mine[j];
            }
        }
    }
    model->graph.starts[model->node_count] = written;
}

size_t structure_edge_count(const struct structure_model *model)
{
    return model->graph.starts[model->node_count];
}

void structure_bfs_start(struct arena *arena, size_t node_count, struct structure_bfs *bfs)
{
    bfs->seen = arena_allocate(arena, (node_count + 1) * sizeof *bfs->seen);
    memset(bfs->seen, 0, (node_count + 1) * sizeof *bfs->seen);
    bfs->previous = arena_allocate(arena, (node_count + 1) * sizeof *bfs->previous);
    bfs->queue = arena_allocate(arena, (node_count + 1) * sizeof *bfs->queue);
    bfs->stamp = 0;
    bfs->count = 0;
}

static void visit(struct structure_bfs *bfs, size_t node, size_t previous)
{
    bfs->seen[node] = bfs->stamp;
    bfs->previous[node] = previous;
    bfs->queue[bfs->count++] = node;
}

void structure_bfs_run(const struct structure_model *model, struct structure_bfs *bfs, size_t source)
{
    bfs->stamp++;
    bfs->count = 0;
    visit(bfs, source, missing);
    for (size_t head = 0; head < bfs->count; head++) {
        size_t node = bfs->queue[head];
        for (size_t i = model->graph.starts[node]; i < model->graph.starts[node + 1]; i++) {
            if (bfs->seen[model->graph.edges[i]] != bfs->stamp) {
                visit(bfs, model->graph.edges[i], node);
            }
        }
    }
}

bool structure_bfs_seen(const struct structure_bfs *bfs, size_t node)
{
    return bfs->seen[node] == bfs->stamp;
}

struct json_value *structure_path_names(const struct structure_model *model, const struct structure_bfs *bfs, size_t target)
{
    size_t length = 0;
    for (size_t node = target; node != missing; node = bfs->previous[node]) {
        length++;
    }
    struct json_value *names = json_new(model->arena, JSON_ARRAY);
    names->items = arena_allocate(model->arena, (length + 1) * sizeof *names->items);
    names->count = length;
    names->capacity = length;
    size_t index = length;
    for (size_t node = target; node != missing; node = bfs->previous[node]) {
        names->items[--index] = model->nodes[node].name;
    }
    return names;
}
