#include "events.h"

#include <stdint.h>

struct events_graph {
    size_t *offsets;
    size_t *targets;
    unsigned long long *mosts;
    unsigned long long *bounds;
    bool *resolved;
    size_t *stamps;
    size_t *queue;
};

static unsigned long long saturated_add(unsigned long long left, unsigned long long right)
{
    return left > UINT64_MAX - right ? UINT64_MAX : left + right;
}

static unsigned long long saturated_times(unsigned long long count, unsigned long long bytes)
{
    return bytes != 0 && count > UINT64_MAX / bytes ? UINT64_MAX : count * bytes;
}

static bool is_edge(const struct events_ref *handler, const struct events_ref *emit)
{
    return handler->form == EVENTS_HANDLER && emit->form == EVENTS_EMIT && handler->instance == emit->instance && handler->row == emit->row;
}

static void count_edges(const struct events_system *system, size_t *offsets)
{
    for (size_t from = 0; from < system->ref_count; from++) {
        for (size_t into = 0; into < system->ref_count; into++) {
            offsets[system->refs[from].kind + 1] += is_edge(&system->refs[from], &system->refs[into]) ? 1 : 0;
        }
    }
    for (size_t kind = 0; kind < EVENTS_KIND_LIMIT; kind++) {
        offsets[kind + 1] += offsets[kind];
    }
}

static void fill_edges(struct arena *arena, const struct events_system *system, struct events_graph *graph)
{
    size_t *next = events_zeroed(arena, EVENTS_KIND_LIMIT, sizeof *next);
    for (size_t kind = 0; kind < EVENTS_KIND_LIMIT; kind++) {
        next[kind] = graph->offsets[kind];
    }
    for (size_t from = 0; from < system->ref_count; from++) {
        for (size_t into = 0; into < system->ref_count; into++) {
            if (!is_edge(&system->refs[from], &system->refs[into])) {
                continue;
            }
            size_t slot = next[system->refs[from].kind]++;
            graph->targets[slot] = system->refs[into].kind;
            graph->mosts[slot] = system->refs[into].most;
        }
    }
}

static void build_graph(struct arena *arena, const struct events_system *system, struct events_graph *graph)
{
    graph->offsets = events_zeroed(arena, EVENTS_KIND_LIMIT + 1, sizeof *graph->offsets);
    count_edges(system, graph->offsets);
    size_t edges = graph->offsets[EVENTS_KIND_LIMIT];
    graph->targets = events_zeroed(arena, edges, sizeof *graph->targets);
    graph->mosts = events_zeroed(arena, edges, sizeof *graph->mosts);
    graph->bounds = events_zeroed(arena, EVENTS_KIND_LIMIT, sizeof *graph->bounds);
    graph->resolved = events_zeroed(arena, EVENTS_KIND_LIMIT, sizeof *graph->resolved);
    graph->stamps = events_zeroed(arena, EVENTS_KIND_LIMIT, sizeof *graph->stamps);
    graph->queue = events_zeroed(arena, EVENTS_KIND_LIMIT, sizeof *graph->queue);
    fill_edges(arena, system, graph);
}

static unsigned long long record_of(const struct events_place *place, size_t kind)
{
    const struct events_entry *entry = events_kind_entry(place, kind);
    return entry == NULL ? UINT64_MAX : entry->record_bytes;
}

static bool resolve_kind(const struct events_place *place, struct events_graph *graph, size_t kind)
{
    unsigned long long sum = record_of(place, kind);
    for (size_t edge = graph->offsets[kind]; edge < graph->offsets[kind + 1]; edge++) {
        if (!graph->resolved[graph->targets[edge]]) {
            return false;
        }
        sum = saturated_add(sum, saturated_times(graph->mosts[edge], graph->bounds[graph->targets[edge]]));
    }
    graph->bounds[kind] = sum;
    graph->resolved[kind] = true;
    return true;
}

static bool resolve_pass(const struct events_place *place, struct events_graph *graph)
{
    bool progress = false;
    for (size_t kind = 0; kind < EVENTS_KIND_LIMIT; kind++) {
        if (!graph->resolved[kind] && resolve_kind(place, graph, kind)) {
            progress = true;
        }
    }
    return progress;
}

static bool reaches_itself(struct events_graph *graph, size_t start)
{
    size_t head = 0;
    size_t tail = 0;
    graph->queue[tail++] = start;
    while (head < tail) {
        size_t kind = graph->queue[head++];
        for (size_t edge = graph->offsets[kind]; edge < graph->offsets[kind + 1]; edge++) {
            size_t target = graph->targets[edge];
            if (target == start) {
                return true;
            }
            if (graph->stamps[target] != start + 1 && !graph->resolved[target]) {
                graph->stamps[target] = start + 1;
                graph->queue[tail++] = target;
            }
        }
    }
    return false;
}

static size_t first_on_cycle(struct events_graph *graph)
{
    for (size_t kind = 0; kind < EVENTS_KIND_LIMIT; kind++) {
        if (!graph->resolved[kind] && reaches_itself(graph, kind)) {
            return kind;
        }
    }
    return EVENTS_KIND_LIMIT;
}

static void over_budget(const struct events_place *place, size_t kind, const char *start, unsigned long long bytes)
{
    if (saturated_add(bytes, EVENTS_REFUSAL_BYTES) <= place->system->step_bytes) {
        return;
    }
    struct arena *arena = place->world->context->arena;
    struct json_value *finding = events_finding(place, "step-budget-exceeded");
    events_put_kind(place, finding, kind);
    json_put_literal(arena, finding, "start", json_literal(arena, start));
    events_put_number(place, finding, "bytes", bytes);
    events_put_number(place, finding, "limit", place->system->step_bytes);
}

static unsigned long long routed_bound(const struct events_place *place, const struct events_graph *graph, size_t kind)
{
    unsigned long long extra = EVENTS_RECEIVED_BYTES - EVENTS_RECORD_BYTES;
    if (record_of(place, kind) <= EVENTS_RECORD_BYTES) {
        extra = EVENTS_REFERENCE_BYTES - EVENTS_RECORD_BYTES;
    }
    return saturated_add(graph->bounds[kind], extra);
}

static unsigned long long refusal_bound(const struct events_place *place, const struct events_graph *graph)
{
    unsigned long long least = EVENTS_RECEIVED_BYTES + EVENTS_REFUSAL_PAYLOAD_BYTES;
    if (!events_consumed(place->system, EVENTS_KIND_REFUSED) || !graph->resolved[EVENTS_KIND_REFUSED]) {
        return least;
    }
    unsigned long long handled = saturated_add(graph->bounds[EVENTS_KIND_REFUSED], EVENTS_RECEIVED_BYTES - EVENTS_RECORD_BYTES);
    return handled > least ? handled : least;
}

static bool routed_earlier(const struct events_application *application, size_t route)
{
    for (size_t index = 0; index < route; index++) {
        if (application->routes[index].into == application->routes[route].into &&
            application->routes[index].into_kind == application->routes[route].into_kind) {
            return true;
        }
    }
    return false;
}

static void check_budgets(const struct events_place *place, const struct events_graph *graph, size_t system)
{
    const struct events_system *read = place->system;
    const struct events_application *application = place->application;
    for (size_t index = 0; index < read->input_count; index++) {
        if (!events_listed(read->inputs, index, read->inputs[index])) {
            over_budget(place, read->inputs[index], "input", graph->bounds[read->inputs[index]]);
        }
    }
    over_budget(place, EVENTS_KIND_STARTED, "started", graph->bounds[EVENTS_KIND_STARTED]);
    for (size_t index = 0; index < application->route_count; index++) {
        const struct events_route *route = &application->routes[index];
        if (route->into == system && !routed_earlier(application, index)) {
            over_budget(place, route->into_kind, "routed", routed_bound(place, graph, route->into_kind));
        }
    }
    over_budget(place, EVENTS_KIND_REFUSED, "refusal", refusal_bound(place, graph));
}

void events_check_bounds(const struct events_place *place, size_t system)
{
    struct events_graph graph;
    build_graph(place->world->context->arena, place->system, &graph);
    bool progress = true;
    while (progress) {
        progress = resolve_pass(place, &graph);
    }
    size_t cycle = first_on_cycle(&graph);
    if (cycle == EVENTS_KIND_LIMIT) {
        check_budgets(place, &graph, system);
        return;
    }
    struct json_value *finding = events_finding(place, "cascade-cycle");
    events_put_kind(place, finding, cycle);
}
