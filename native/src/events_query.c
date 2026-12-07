#include "events.h"

static bool has_ref(const struct events_system *system, size_t kind, bool emitted)
{
    for (size_t index = 0; index < system->ref_count; index++) {
        const struct events_ref *ref = &system->refs[index];
        if (ref->kind == kind && (ref->form == EVENTS_EMIT) == emitted) {
            return true;
        }
    }
    return false;
}

bool events_consumed(const struct events_system *system, size_t kind)
{
    return has_ref(system, kind, false);
}

bool events_emitted(const struct events_system *system, size_t kind)
{
    return has_ref(system, kind, true);
}

bool events_routed_from(const struct events_application *application, size_t system, size_t kind)
{
    for (size_t index = 0; index < application->route_count; index++) {
        if (application->routes[index].from == system && application->routes[index].from_kind == kind) {
            return true;
        }
    }
    return false;
}

bool events_routed_into(const struct events_application *application, size_t system, size_t kind)
{
    for (size_t index = 0; index < application->route_count; index++) {
        if (application->routes[index].into == system && application->routes[index].into_kind == kind) {
            return true;
        }
    }
    return false;
}

bool events_listed(const size_t *kinds, size_t count, size_t kind)
{
    for (size_t index = 0; index < count; index++) {
        if (kinds[index] == kind) {
            return true;
        }
    }
    return false;
}
