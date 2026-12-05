#include "mutants_links.h"

#include "buffer.h"
#include "pyrepr.h"
#include "pyvalue.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const char perf_kit[] = "gate//ctest:perf";

struct link_edge {
    const struct json_value *value;
    size_t node;
};

struct link_node {
    struct text label;
    bool linkable;
    bool resolved;
    bool ordered;
    struct link_edge *edges;
    size_t edge_count;
    size_t *sorted;
    size_t sorted_count;
    unsigned seen;
    unsigned wanted;
    unsigned active;
    unsigned done;
};

struct link_visit {
    size_t node;
    size_t next;
};

static struct link_node *node_at(const struct link_graph *graph, size_t index)
{
    return (struct link_node *)(void *)graph->nodes.bytes + index;
}

static size_t node_of(struct link_graph *graph, struct text label)
{
    struct arena *arena = graph->context->arena;
    const struct json_value *known = json_get(graph->names, label);
    if (known != NULL) {
        return (size_t)known->integer;
    }
    struct link_node node;
    memset(&node, 0, sizeof node);
    node.label = label;
    node.linkable = text_set_has(&graph->layout->libs.strings, label) || text_set_has(&graph->layout->external.strings, label);
    size_t index = graph->nodes.length / sizeof node;
    buffer_add(&graph->nodes, (const char *)&node, sizeof node);
    json_put(arena, graph->names, label, json_integer(arena, (long long)index));
    return index;
}

static void start_buffers(struct link_graph *graph)
{
    buffer_start(&graph->nodes, graph->context->arena);
    buffer_start(&graph->stack, graph->context->arena);
    buffer_start(&graph->wanted, graph->context->arena);
    buffer_start(&graph->unresolved, graph->context->arena);
    buffer_start(&graph->visits, graph->context->arena);
    buffer_start(&graph->finished, graph->context->arena);
}

void mutants_links_start(struct judge_context *context, const struct layout *layout, struct link_graph *graph)
{
    struct arena *arena = context->arena;
    const struct json_value *external = layout->external.members;
    struct json_value **odd = arena_allocate(arena, (external->count + 1) * sizeof *odd);
    size_t count = 0;
    for (size_t i = 0; i < external->count; i++) {
        if (external->items[i]->kind != JSON_STRING) {
            odd[count++] = external->items[i];
        }
    }
    memset(graph, 0, sizeof *graph);
    graph->context = context;
    graph->layout = layout;
    graph->links = layout->links != NULL ? layout->links : layout->deps;
    graph->names = json_new(arena, JSON_OBJECT);
    start_buffers(graph);
    pyset_build(arena, odd, count, &graph->external);
}

static bool resolve_edges(struct link_graph *graph, size_t index)
{
    struct json_value *items = NULL;
    if (node_at(graph, index)->resolved) {
        return true;
    }
    if (!pyaccess_key_text(judge_access(graph->context), graph->links, node_at(graph, index)->label, &items)) {
        return false;
    }
    struct link_edge *edges = arena_allocate(graph->context->arena, (items->count + 1) * sizeof *edges);
    for (size_t i = 0; i < items->count; i++) {
        edges[i].value = items->items[i];
        edges[i].node = items->items[i]->kind == JSON_STRING ? node_of(graph, items->items[i]->string) : SIZE_MAX;
    }
    struct link_node *node = node_at(graph, index);
    node->edges = edges;
    node->edge_count = items->count;
    node->resolved = true;
    return true;
}

static bool push_links(struct link_graph *graph, size_t index)
{
    if (!resolve_edges(graph, index)) {
        return false;
    }
    const struct link_node *node = node_at(graph, index);
    buffer_add(&graph->stack, (const char *)node->edges, node->edge_count * sizeof *node->edges);
    return true;
}

static bool push_roots(struct link_graph *graph, const struct link_roots *roots)
{
    for (size_t i = 0; i < roots->tests.count; i++) {
        if (!push_links(graph, node_of(graph, roots->tests.items[i]))) {
            return false;
        }
    }
    if (!push_links(graph, graph->module)) {
        return false;
    }
    for (size_t i = 0; i < roots->binaries.count; i++) {
        if (!push_links(graph, node_of(graph, roots->binaries.items[i]))) {
            return false;
        }
    }
    return true;
}

static void add_unresolved(struct link_graph *graph, const struct json_value *value)
{
    buffer_add(&graph->unresolved, (const char *)&value, sizeof value);
}

static bool reach_odd(struct link_graph *graph, const struct json_value *value)
{
    struct pyaccess access = judge_access(graph->context);
    if (!pyvalue_hashable(access, value)) {
        return false;
    }
    if (pyset_has(&graph->external, value)) {
        struct buffer message;
        buffer_start(&message, access.arena);
        pyrepr_value(&message, value);
        return pyaccess_raise(access, "KeyError", buffer_text(&message));
    }
    add_unresolved(graph, value);
    return true;
}

static bool reach(struct link_graph *graph, struct link_edge edge)
{
    if (edge.node == SIZE_MAX) {
        return reach_odd(graph, edge.value);
    }
    struct link_node *node = node_at(graph, edge.node);
    if (edge.node == graph->module || node->seen == graph->generation || text_is(node->label, perf_kit)) {
        return true;
    }
    node->seen = graph->generation;
    if (!node->linkable) {
        add_unresolved(graph, edge.value);
        return true;
    }
    node->wanted = graph->generation;
    buffer_add(&graph->wanted, (const char *)&edge.node, sizeof edge.node);
    return push_links(graph, edge.node);
}

static bool reach_all(struct link_graph *graph)
{
    while (graph->stack.length > 0) {
        struct link_edge edge;
        graph->stack.length -= sizeof edge;
        memcpy(&edge, graph->stack.bytes + graph->stack.length, sizeof edge);
        if (!reach(graph, edge)) {
            return false;
        }
    }
    return true;
}

struct named_node {
    struct text label;
    size_t node;
};

static int compare_named(const void *left, const void *right)
{
    return text_compare(((const struct named_node *)left)->label, ((const struct named_node *)right)->label);
}

static void sort_nodes(const struct link_graph *graph, size_t *nodes, size_t count)
{
    struct arena scratch;
    arena_open(&scratch);
    struct named_node *named = arena_allocate(&scratch, (count + 1) * sizeof *named);
    for (size_t i = 0; i < count; i++) {
        named[i] = (struct named_node){node_at(graph, nodes[i])->label, nodes[i]};
    }
    qsort(named, count, sizeof *named, compare_named);
    for (size_t i = 0; i < count; i++) {
        nodes[i] = named[i].node;
    }
    arena_close(&scratch);
}

static bool sort_edges(const struct link_graph *graph, struct link_node *node)
{
    struct arena *arena = graph->context->arena;
    struct json_value **values = arena_allocate(arena, (node->edge_count + 1) * sizeof *values);
    node->sorted = arena_allocate(arena, (node->edge_count + 1) * sizeof *node->sorted);
    node->sorted_count = 0;
    for (size_t i = 0; i < node->edge_count; i++) {
        values[i] = (struct json_value *)(size_t)node->edges[i].value;
        if (node->edges[i].node != SIZE_MAX) {
            node->sorted[node->sorted_count++] = node->edges[i].node;
        }
    }
    node->ordered = true;
    if (node->sorted_count < node->edge_count) {
        return pyvalue_sort(judge_access(graph->context), values, node->edge_count);
    }
    sort_nodes(graph, node->sorted, node->sorted_count);
    return true;
}

static bool refuse_cycle(const struct link_graph *graph, struct text label)
{
    struct buffer message;
    buffer_start(&message, graph->context->arena);
    buffer_add_string(&message, "the libraries depend on each other in a cycle through ");
    buffer_add_text(&message, label);
    return judge_internal_error(graph->context, buffer_text(&message));
}

static bool enter(struct link_graph *graph, size_t index)
{
    struct link_node *node = node_at(graph, index);
    if (node->active == graph->generation) {
        return refuse_cycle(graph, node->label);
    }
    if (node->done == graph->generation) {
        return true;
    }
    if (!node->ordered && !sort_edges(graph, node)) {
        return false;
    }
    struct link_visit visit = {index, 0};
    node->active = graph->generation;
    buffer_add(&graph->visits, (const char *)&visit, sizeof visit);
    return true;
}

static bool step(struct link_graph *graph)
{
    struct link_visit *visit = (struct link_visit *)(void *)(graph->visits.bytes + graph->visits.length) - 1;
    struct link_node *node = node_at(graph, visit->node);
    while (visit->next < node->sorted_count) {
        size_t dep = node->sorted[visit->next++];
        if (node_at(graph, dep)->wanted == graph->generation) {
            return enter(graph, dep);
        }
    }
    node->active = 0;
    node->done = graph->generation;
    buffer_add(&graph->finished, (const char *)&node->label, sizeof node->label);
    graph->visits.length -= sizeof *visit;
    return true;
}

static bool visit_wanted(struct link_graph *graph)
{
    size_t *wanted = (size_t *)(void *)graph->wanted.bytes;
    size_t count = graph->wanted.length / sizeof *wanted;
    sort_nodes(graph, wanted, count);
    for (size_t i = 0; i < count; i++) {
        if (!enter(graph, wanted[i])) {
            return false;
        }
        while (graph->visits.length > 0) {
            if (!step(graph)) {
                return false;
            }
        }
    }
    return true;
}

static void start_module(struct link_graph *graph, struct text module)
{
    graph->generation++;
    graph->module = node_of(graph, module);
    graph->stack.length = 0;
    graph->wanted.length = 0;
    graph->unresolved.length = 0;
    graph->visits.length = 0;
    graph->finished.length = 0;
}

struct text_list mutants_links_order(const struct link_graph *graph)
{
    const struct text *finished = (const struct text *)(const void *)graph->finished.bytes;
    size_t count = graph->finished.length / sizeof *finished;
    struct text_list order = {arena_allocate(graph->context->arena, (count + 1) * sizeof *order.items), count};
    for (size_t i = 0; i < count; i++) {
        order.items[i] = finished[count - 1 - i];
    }
    return order;
}

bool mutants_links_unresolved(struct link_graph *graph, const struct link_roots *roots, struct json_value **unresolved)
{
    start_module(graph, roots->module);
    if (!push_roots(graph, roots) || !reach_all(graph) || !visit_wanted(graph)) {
        return false;
    }
    struct json_value **values = (struct json_value **)(void *)graph->unresolved.bytes;
    return pyset_sorted(judge_access(graph->context), values, graph->unresolved.length / sizeof *values, unresolved);
}
