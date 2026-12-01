#include "layering_run.h"

#include <string.h>

static const char *const kind_order[] = {"composition", "data", "port", "pure"};

struct edge_scope {
    const struct layering_run *run;
    const struct facts *source;
    const struct facts *target;
    struct text from_layer;
    struct text to_layer;
};

static struct json_value *loose_finding(const struct edge_scope *scope, const char *rule)
{
    struct arena *arena = scope->run->context->arena;
    struct json_value *finding = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, finding, "rule", json_literal(arena, rule));
    json_put_literal(arena, finding, "severity", json_literal(arena, "error"));
    json_put_literal(arena, finding, "target", json_string(arena, scope->source->label));
    json_put_literal(arena, finding, "dep", json_string(arena, scope->target->label));
    return finding;
}

static void add_where(const struct edge_scope *scope, const char *rule)
{
    struct arena *arena = scope->run->context->arena;
    struct json_value *finding = loose_finding(scope, rule);
    json_put_literal(arena, finding, "from_layer", json_string(arena, scope->from_layer));
    json_put_literal(arena, finding, "to_layer", json_string(arena, scope->to_layer));
    json_append(arena, scope->run->context->result->findings, finding);
}

static bool endpoint_matches(const struct architecture *architecture, struct text endpoint, struct text label, struct text layer)
{
    return layering_is_layer(architecture, endpoint) ? text_equal(endpoint, layer) : text_equal(endpoint, label);
}

static bool allows(const struct edge_scope *scope, const struct layer_edge *edge)
{
    const struct architecture *architecture = scope->run->architecture;
    return endpoint_matches(architecture, edge->source, scope->source->label, scope->from_layer) &&
           endpoint_matches(architecture, edge->target, scope->target->label, scope->to_layer);
}

static struct json_value *symbol_problems(const struct edge_scope *scope, const struct layer_edge *edge)
{
    struct arena *arena = scope->run->context->arena;
    struct json_value *problems = json_new(arena, JSON_ARRAY);
    struct text_set exports = facts_exports(arena, scope->target);
    struct text_set own = facts_exports(arena, scope->source);
    for (size_t i = 0; i < scope->source->unit_count; i++) {
        const struct facts_unit *unit = &scope->source->units[i];
        struct text_set foreign = text_set_minus(arena, &unit->undefined, &own);
        struct text_set used = text_set_meet(arena, &foreign, &exports);
        for (size_t j = 0; j < used.count; j++) {
            if (text_set_has(&edge->symbols, used.items[j])) {
                continue;
            }
            struct json_value *finding = loose_finding(scope, "edge-kind-violation");
            json_put_literal(arena, finding, "kind", json_string(arena, edge->kind));
            json_put_literal(arena, finding, "unit", json_string(arena, unit->name));
            json_put_literal(arena, finding, "symbol", json_string(arena, used.items[j]));
            json_append(arena, problems, finding);
        }
    }
    return problems;
}

static struct json_value *edge_problems(const struct edge_scope *scope, const struct layer_edge *edge, bool composition_ok)
{
    struct arena *arena = scope->run->context->arena;
    if (text_is(edge->kind, "composition") && !composition_ok) {
        struct json_value *problems = json_new(arena, JSON_ARRAY);
        struct json_value *finding = loose_finding(scope, "edge-kind-violation");
        json_put_literal(arena, finding, "kind", json_string(arena, edge->kind));
        json_put_literal(arena, finding, "reason", json_literal(arena, "composition-not-permitted"));
        json_append(arena, problems, finding);
        return problems;
    }
    if (text_is(edge->kind, "pure") || text_is(edge->kind, "composition")) {
        return NULL;
    }
    struct json_value *problems = symbol_problems(scope, edge);
    return problems->count > 0 ? problems : NULL;
}

static struct json_value *fewest_problems(const struct edge_scope *scope, size_t *allowing)
{
    const struct architecture *architecture = scope->run->architecture;
    bool composition_ok = layering_any(&architecture->composition, scope->source->label);
    struct json_value *best = NULL;
    *allowing = 0;
    for (size_t rank = 0; rank < 4; rank++) {
        for (size_t i = 0; i < architecture->edge_count; i++) {
            const struct layer_edge *edge = &architecture->edges[i];
            if (!text_is(edge->kind, kind_order[rank]) || !allows(scope, edge)) {
                continue;
            }
            *allowing += 1;
            struct json_value *problems = edge_problems(scope, edge, composition_ok);
            if (problems == NULL) {
                return json_new(scope->run->context->arena, JSON_ARRAY);
            }
            best = best == NULL || problems->count < best->count ? problems : best;
        }
    }
    return best;
}

void layering_edge_findings(const struct layering_run *run, size_t source, size_t target)
{
    struct edge_scope scope = {run, run->governed[source], run->governed[target], run->layer_of[source], run->layer_of[target]};
    const struct architecture *architecture = run->architecture;
    if (layering_rank(architecture, scope.to_layer) > layering_rank(architecture, scope.from_layer)) {
        add_where(&scope, "upward-edge");
    }
    size_t allowing = 0;
    struct json_value *chosen = fewest_problems(&scope, &allowing);
    if (allowing == 0) {
        add_where(&scope, "undeclared-edge");
        return;
    }
    for (size_t i = 0; chosen != NULL && i < chosen->count; i++) {
        json_append(run->context->arena, run->context->result->findings, chosen->items[i]);
    }
}
