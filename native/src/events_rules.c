#include "events.h"

static const char *const form_names[] = {"handler", "emit", "fold"};

static struct json_value *row_finding(const struct events_place *place, const char *rule, const struct events_ref *ref)
{
    struct arena *arena = place->world->context->arena;
    struct json_value *finding = events_finding(place, rule);
    events_put_instance(place, finding, ref->instance);
    json_put_literal(arena, finding, "row", json_literal(arena, form_names[ref->form]));
    events_put_kind(place, finding, ref->kind);
    return finding;
}

void events_check_crossings(const struct events_place *place)
{
    const struct events_system *system = place->system;
    for (size_t index = 0; index < system->ref_count; index++) {
        const struct events_ref *ref = &system->refs[index];
        const struct events_entry *entry = events_kind_entry(place, ref->kind);
        size_t scope = events_instance_scope(system, &system->instances[ref->instance]);
        if (entry->internal && events_scope_of(ref->kind) != scope) {
            row_finding(place, "internal-event-crosses-subsystem", ref);
        }
    }
}

static bool linked(const struct events_application *application, size_t system, const struct events_ref *ref)
{
    bool out = events_routed_from(application, system, ref->kind);
    if (ref->form == EVENTS_EMIT) {
        return out;
    }
    return (ref->form == EVENTS_FOLD && out) || events_routed_into(application, system, ref->kind);
}

void events_check_links(const struct events_place *place, size_t system)
{
    const struct events_system *read = place->system;
    for (size_t index = 0; index < read->ref_count; index++) {
        const struct events_ref *ref = &read->refs[index];
        if (events_scope_of(ref->kind) == EVENTS_SCOPE_FOREIGN && !linked(place->application, system, ref)) {
            row_finding(place, "cross-system-without-link", ref);
        }
    }
}

static bool selector_in(const struct events_system *system, size_t subsystem, struct text name)
{
    for (size_t index = 0; index < system->instance_count; index++) {
        const struct events_module *module = system->instances[index].module;
        if (system->instances[index].subsystem != subsystem) {
            continue;
        }
        for (size_t selector = 0; selector < module->selector_count; selector++) {
            if (text_equal(module->selectors[selector].name, name)) {
                return true;
            }
        }
    }
    return false;
}

static const char *read_fault(const struct events_system *system, size_t subsystem, struct text name)
{
    size_t shared = system->subsystem_count;
    if ((subsystem < shared && selector_in(system, subsystem, name)) || selector_in(system, shared, name)) {
        return NULL;
    }
    for (size_t other = 0; other < shared; other++) {
        if (other != subsystem && selector_in(system, other, name)) {
            return "other-subsystem";
        }
    }
    return "no-selector";
}

static void check_instance_reads(const struct events_place *place, size_t instance)
{
    struct arena *arena = place->world->context->arena;
    const struct events_instance *read = &place->system->instances[instance];
    for (size_t index = 0; index < read->module->read_count; index++) {
        const char *fault = read_fault(place->system, read->subsystem, read->module->reads[index]);
        if (fault == NULL) {
            continue;
        }
        struct json_value *finding = events_finding(place, "read-outside-subsystem");
        events_put_instance(place, finding, instance);
        json_put_text(arena, finding, "selector", read->module->reads[index]);
        json_put_literal(arena, finding, "reason", json_literal(arena, fault));
    }
}

void events_check_reads(const struct events_place *place)
{
    for (size_t index = 0; index < place->system->instance_count; index++) {
        check_instance_reads(place, index);
    }
}
