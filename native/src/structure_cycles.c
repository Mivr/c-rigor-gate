#include "structure_model.h"

#include "buffer.h"

#include <string.h>

static const size_t missing = (size_t)-1;

struct tarjan {
    const struct structure_model *model;
    size_t *index;
    size_t *low;
    size_t *component;
    size_t *stack;
    size_t stack_count;
    size_t *work_node;
    size_t *work_edge;
    size_t work_count;
    size_t counter;
    size_t components;
};

static size_t *sizes(struct arena *arena, size_t count, bool fill)
{
    size_t *items = arena_allocate(arena, (count + 1) * sizeof *items);
    if (fill) {
        memset(items, 0xFF, (count + 1) * sizeof *items);
    }
    return items;
}

static void enter(struct tarjan *state, size_t node)
{
    state->index[node] = state->counter;
    state->low[node] = state->counter++;
    state->stack[state->stack_count++] = node;
    state->work_node[state->work_count] = node;
    state->work_edge[state->work_count++] = state->model->graph.starts[node];
}

static void pop_component(struct tarjan *state, size_t node)
{
    size_t top = missing;
    while (top != node) {
        top = state->stack[--state->stack_count];
        state->component[top] = state->components;
    }
    state->components++;
}

static void leave(struct tarjan *state, size_t node)
{
    state->work_count--;
    if (state->work_count > 0) {
        size_t parent = state->work_node[state->work_count - 1];
        state->low[parent] = state->low[parent] < state->low[node] ? state->low[parent] : state->low[node];
    }
    if (state->low[node] == state->index[node]) {
        pop_component(state, node);
    }
}

static bool advance(struct tarjan *state)
{
    size_t top = state->work_count - 1;
    size_t node = state->work_node[top];
    const struct structure_graph *graph = &state->model->graph;
    while (state->work_edge[top] < graph->starts[node + 1]) {
        size_t next = graph->edges[state->work_edge[top]++];
        if (state->index[next] == missing) {
            enter(state, next);
            return true;
        }
        if (state->component[next] == missing && state->index[next] < state->low[node]) {
            state->low[node] = state->index[next];
        }
    }
    leave(state, node);
    return false;
}

static void strongly_connected(struct tarjan *state)
{
    for (size_t root = 0; root < state->model->node_count; root++) {
        if (state->index[root] != missing) {
            continue;
        }
        enter(state, root);
        while (state->work_count > 0) {
            advance(state);
        }
    }
}

static bool calls_itself(const struct structure_model *model, size_t node)
{
    for (size_t i = model->graph.starts[node]; i < model->graph.starts[node + 1]; i++) {
        if (model->graph.edges[i] == node) {
            return true;
        }
    }
    return false;
}

static struct text cycle_entry(const struct structure_model *model, size_t node)
{
    const struct structure_function *func = model->nodes[node].func;
    struct buffer entry;
    buffer_start(&entry, model->arena);
    buffer_add_text(&entry, func->name);
    buffer_add_string(&entry, " (");
    buffer_add_text(&entry, structure_where(model->arena, func->file, func->line));
    buffer_add_byte(&entry, ')');
    return buffer_text(&entry);
}

static bool closes_cycle(const struct structure_model *model, const struct tarjan *state, struct structure_bfs *bfs, size_t node)
{
    size_t start = bfs->queue[0];
    for (size_t i = model->graph.starts[node]; i < model->graph.starts[node + 1]; i++) {
        size_t next = model->graph.edges[i];
        if (next == start) {
            return true;
        }
        if (state->component[next] == state->component[start] && bfs->seen[next] != bfs->stamp) {
            bfs->seen[next] = bfs->stamp;
            bfs->previous[next] = node;
            bfs->queue[bfs->count++] = next;
        }
    }
    return false;
}

static size_t cycle_end(const struct structure_model *model, const struct tarjan *state, struct structure_bfs *bfs, size_t start)
{
    bfs->stamp++;
    bfs->count = 0;
    bfs->seen[start] = bfs->stamp;
    bfs->previous[start] = missing;
    bfs->queue[bfs->count++] = start;
    for (size_t head = 0; head < bfs->count; head++) {
        if (closes_cycle(model, state, bfs, bfs->queue[head])) {
            return bfs->queue[head];
        }
    }
    return missing;
}

static void cycle_finding(struct structure_model *model, const struct tarjan *state, struct structure_bfs *bfs, size_t start)
{
    size_t last = cycle_end(model, state, bfs, start);
    struct json_value *cycle = json_new(model->arena, JSON_ARRAY);
    struct json_value *path = structure_path_names(model, bfs, last);
    for (size_t i = 0, node = last; i < path->count; i++) {
        path->items[path->count - 1 - i] = json_string(model->arena, cycle_entry(model, node));
        node = bfs->previous[node];
    }
    for (size_t i = 0; i < path->count; i++) {
        json_append(model->arena, cycle, path->items[i]);
    }
    json_append(model->arena, cycle, json_string(model->arena, cycle_entry(model, start)));
    struct json_value *finding = structure_finding(model, "recursion", SEVERITY_ERROR);
    structure_put_who(model, finding, start);
    json_put_literal(model->arena, finding, "cycle", cycle);
}

void structure_recursion_findings(struct structure_model *model)
{
    size_t count = model->node_count;
    struct tarjan state = {model, sizes(model->arena, count, true), sizes(model->arena, count, false), sizes(model->arena, count, true),
                           sizes(model->arena, count, false), 0, sizes(model->arena, count, false), sizes(model->arena, count, false), 0, 0, 0};
    strongly_connected(&state);
    size_t *first = sizes(model->arena, state.components, true);
    size_t *members = sizes(model->arena, state.components, false);
    memset(members, 0, (state.components + 1) * sizeof *members);
    for (size_t node = 0; node < count; node++) {
        size_t component = state.component[node];
        first[component] = first[component] == missing ? node : first[component];
        members[component]++;
    }
    struct structure_bfs bfs;
    structure_bfs_start(model->arena, count, &bfs);
    for (size_t i = 0; i < state.components; i++) {
        if (members[i] > 1 || calls_itself(model, first[i])) {
            cycle_finding(model, &state, &bfs, first[i]);
        }
    }
}
