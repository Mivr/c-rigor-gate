#include "events.h"

#include <stdint.h>

struct json_value *events_finding(const struct events_place *place, const char *rule)
{
    struct judge_context *context = place->world->context;
    struct json_value *finding = judge_finding(context, rule, SEVERITY_ERROR);
    if (place->application != NULL) {
        json_put_text(context->arena, finding, "application", place->application->name);
    }
    if (place->system != NULL) {
        json_put_text(context->arena, finding, "system", place->system->name);
    }
    return finding;
}

void events_put_kind(const struct events_place *place, struct json_value *finding, size_t kind)
{
    struct arena *arena = place->world->context->arena;
    const struct events_entry *entry = events_kind_entry(place, kind);
    if (entry == NULL) {
        json_put_literal(arena, finding, "kind", json_integer(arena, (long long)kind));
        return;
    }
    json_put_text(arena, finding, "kind", entry->name);
    json_put_text(arena, finding, "catalog", entry->catalog);
}

void events_put_instance(const struct events_place *place, struct json_value *finding, size_t instance)
{
    struct arena *arena = place->world->context->arena;
    const struct events_instance *read = &place->system->instances[instance];
    json_put_text(arena, finding, "module", read->module->name);
    if (read->subsystem < place->system->subsystem_count) {
        json_put_text(arena, finding, "subsystem", place->system->subsystems[read->subsystem].name);
    } else {
        json_put_literal(arena, finding, "subsystem", json_new(arena, JSON_NULL));
    }
}

void events_put_number(const struct events_place *place, struct json_value *finding, const char *key, unsigned long long number)
{
    struct arena *arena = place->world->context->arena;
    long long shown = number > (unsigned long long)INT64_MAX ? INT64_MAX : (long long)number;
    json_put_literal(arena, finding, key, json_integer(arena, shown));
}

void events_unreadable(const struct events_place *place, const char *form, struct text detail)
{
    struct arena *arena = place->world->context->arena;
    struct json_value *finding = events_finding(place, "wiring-unreadable");
    json_put_literal(arena, finding, "form", json_literal(arena, form));
    json_put_text(arena, finding, "detail", detail);
}
