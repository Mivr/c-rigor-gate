#include "events.h"

static bool unconsumed(const struct events_place *place, size_t system, size_t kind)
{
    const struct events_system *read = &place->application->systems[system];
    struct events_place there = *place;
    there.system =read;
    if (events_kind_entry(&there,kind)->recorded_only || events_listed(read->outlets, read->outlet_count, kind)) {
        return false;
    }
    return !events_routed_from(place->application, system, kind) && !events_consumed(read, kind);
}

static struct json_value *kind_finding(const struct events_place *place, size_t kind, const char *reason)
{
    struct arena *arena = place->world->context->arena;
    struct json_value *finding = events_finding(place, "event-without-subscriber");
    events_put_kind(place, finding, kind);
    json_put_literal(arena, finding, "reason", json_literal(arena, reason));
    return finding;
}

static bool emitted_before(const struct events_system *system, size_t ref)
{
    for (size_t index = 0; index < ref; index++) {
        const struct events_ref *earlier = &system->refs[index];
        if (earlier->form == EVENTS_EMIT && earlier->instance == system->refs[ref].instance && earlier->kind == system->refs[ref].kind) {
            return true;
        }
    }
    return false;
}

static void check_emitted(const struct events_place *place, size_t system)
{
    const struct events_system *read = place->system;
    for (size_t index = 0; index < read->ref_count; index++) {
        const struct events_ref *ref = &read->refs[index];
        if (ref->form == EVENTS_EMIT && !emitted_before(read, index) && unconsumed(place, system, ref->kind)) {
            events_put_instance(place, kind_finding(place, ref->kind, "emitted"), ref->instance);
        }
    }
}

static void check_inputs(const struct events_place *place, size_t system)
{
    const struct events_system *read = place->system;
    for (size_t index = 0; index < read->input_count; index++) {
        size_t kind = read->inputs[index];
        if (events_listed(read->inputs, index, kind)) {
            continue;
        }
        if (unconsumed(place, system, kind)) {
            kind_finding(place, kind, "input");
        } else if (events_scope_of(kind) == EVENTS_SCOPE_FOREIGN && !events_routed_from(place->application, system, kind)) {
            kind_finding(place, kind, "foreign-input-without-route");
        }
    }
}

void events_check_subscribers(const struct events_place *place, size_t system)
{
    check_emitted(place, system);
    check_inputs(place, system);
}

static bool read_in(const struct events_place *place, size_t system, size_t kind)
{
    const struct events_system *read = &place->application->systems[system];
    struct events_place there = *place;
    there.system =read;
    return events_kind_entry(&there,kind)->recorded_only || events_listed(read->outlets, read->outlet_count, kind) ||
           events_consumed(read, kind);
}

static bool stored_in(const struct events_system *system, size_t kind)
{
    return kind == EVENTS_KIND_STARTED || events_listed(system->inputs, system->input_count, kind) || events_emitted(system, kind);
}

static struct json_value *route_finding(const struct events_place *place, const struct events_route *route, const char *rule)
{
    struct arena *arena = place->world->context->arena;
    struct events_place there = *place;
    there.system =&place->application->systems[route->from];
    struct json_value *finding = events_finding(&there,rule);
    events_put_kind(&there,finding, route->from_kind);
    json_put_literal(arena, finding, "row", json_literal(arena, "route"));
    json_put_text(arena, finding, "into", place->application->systems[route->into].name);
    return finding;
}

static void put_reason(const struct events_place *place, struct json_value *finding, const char *reason)
{
    struct arena *arena = place->world->context->arena;
    json_put_literal(arena, finding, "reason", json_literal(arena, reason));
}

static bool internal_end(const struct events_place *place, size_t system, size_t kind)
{
    struct events_place there = *place;
    there.system =&place->application->systems[system];
    return events_kind_entry(&there,kind)->internal;
}

void events_check_routes(const struct events_place *place)
{
    const struct events_application *application = place->application;
    for (size_t index = 0; index < application->route_count; index++) {
        const struct events_route *route = &application->routes[index];
        if (internal_end(place, route->from, route->from_kind) || internal_end(place, route->into, route->into_kind)) {
            route_finding(place, route, "internal-event-crosses-subsystem");
        }
        if (!read_in(place, route->into, route->into_kind)) {
            put_reason(place, route_finding(place, route, "event-without-subscriber"), "routed-in");
        }
        if (!stored_in(&application->systems[route->from], route->from_kind)) {
            put_reason(place, route_finding(place, route, "event-without-subscriber"), "route-without-source");
        }
    }
}
