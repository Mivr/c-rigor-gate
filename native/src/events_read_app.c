#include "events.h"

static bool read_kinds(struct events_reader reader, const struct json_value *list, size_t **kinds, size_t *count)
{
    bool good = list != NULL;
    *count = good ? list->count : 0;
    *kinds = events_zeroed(reader.context->arena, *count, sizeof **kinds);
    for (size_t index = 0; good && index < *count; index++) {
        good = events_shape(reader, list->items[index], 1) && events_kind(reader, list->items[index], "kind", &(*kinds)[index]);
    }
    return good;
}

static bool read_ends(struct events_reader reader, const struct json_value *object, struct events_system *system)
{
    const struct json_value *inputs = NULL;
    const struct json_value *outlets = NULL;
    return events_list(reader, object, "inputs", &inputs) && events_list(reader, object, "outlets", &outlets) &&
           read_kinds(reader, inputs, &system->inputs, &system->input_count) &&
           read_kinds(reader, outlets, &system->outlets, &system->outlet_count);
}

static bool read_bind(struct events_reader reader, const struct json_value *row, struct events_bind *bind)
{
    unsigned long long slot = 0;
    bool good = events_shape(reader, row, 2) && events_count(reader, row, "slot", &slot) && events_kind(reader, row, "kind", &bind->kind);
    bind->slot = (size_t)slot;
    return good;
}

static bool read_instance(struct events_reader reader, const struct json_value *object, struct events_instance *instance, size_t subsystem)
{
    const struct json_value *binds = NULL;
    instance->subsystem = subsystem;
    if (!events_shape(reader, object, 2) || !events_name(reader, object, "module", &instance->module_object) ||
        !events_list(reader, object, "binds", &binds)) {
        return false;
    }
    instance->bind_count = binds->count;
    instance->binds = events_zeroed(reader.context->arena, binds->count, sizeof *instance->binds);
    bool good = true;
    for (size_t index = 0; good && index < binds->count; index++) {
        good = read_bind(reader, binds->items[index], &instance->binds[index]);
    }
    return good;
}

static size_t count_instances(struct events_reader reader, const struct json_value *subsystems, const struct json_value *shared, bool *good)
{
    size_t total = shared->count;
    for (size_t index = 0; *good && index < subsystems->count; index++) {
        const struct json_value *instances = NULL;
        *good = events_list(reader, subsystems->items[index], "instances", &instances);
        total += *good ? instances->count : 0;
    }
    return total;
}

static bool read_subsystem(struct events_reader reader, const struct json_value *object, struct events_system *system, size_t subsystem)
{
    const struct json_value *instances = NULL;
    struct events_subsystem *read = &system->subsystems[subsystem];
    bool good = events_shape(reader, object, 3) && events_name(reader, object, "name", &read->name) &&
                events_name(reader, object, "catalog", &read->catalog_name) && events_list(reader, object, "instances", &instances);
    for (size_t index = 0; good && index < instances->count; index++) {
        good = read_instance(reader, instances->items[index], &system->instances[system->instance_count++], subsystem);
    }
    return good;
}

static bool read_foreign(struct events_reader reader, const struct json_value *object, struct events_system *system)
{
    const struct json_value *foreign = json_get_literal(object, "foreign");
    system->foreign_name.bytes = NULL;
    system->foreign_name.length = 0;
    return (foreign != NULL && foreign->kind == JSON_NULL) || events_name(reader, object, "foreign", &system->foreign_name);
}

static bool read_parts(struct events_reader reader, const struct json_value *object, struct events_system *system)
{
    const struct json_value *subsystems = NULL;
    const struct json_value *shared = NULL;
    bool good = events_list(reader, object, "subsystems", &subsystems) && events_list(reader, object, "shared", &shared);
    size_t total = good ? count_instances(reader, subsystems, shared, &good) : 0;
    system->subsystem_count = good ? subsystems->count : 0;
    system->subsystems = events_zeroed(reader.context->arena, system->subsystem_count, sizeof *system->subsystems);
    system->instances = events_zeroed(reader.context->arena, total, sizeof *system->instances);
    for (size_t index = 0; good && index < subsystems->count; index++) {
        good = read_subsystem(reader, subsystems->items[index], system, index);
    }
    for (size_t index = 0; good && index < shared->count; index++) {
        good = read_instance(reader, shared->items[index], &system->instances[system->instance_count++], system->subsystem_count);
    }
    return good;
}

static bool read_system(struct judge_context *context, const struct json_value *object, struct events_system *system)
{
    struct events_reader reader = {context, "a system"};
    return events_shape(reader, object, 7) && events_name(reader, object, "name", &system->name) &&
           events_count(reader, object, "step_bytes", &system->step_bytes) && read_foreign(reader, object, system) &&
           read_parts(reader, object, system) && read_ends(reader, object, system);
}

static bool read_route(struct events_reader reader, const struct json_value *object, struct events_route *route)
{
    unsigned long long from = 0;
    unsigned long long into = 0;
    bool good = events_shape(reader, object, 4) && events_count(reader, object, "from", &from) && events_kind(reader, object, "from_kind", &route->from_kind) &&
                events_count(reader, object, "into", &into) && events_kind(reader, object, "into_kind", &route->into_kind);
    route->from = (size_t)from;
    route->into = (size_t)into;
    return good;
}

static bool read_systems(struct judge_context *context, const struct json_value *object, struct events_application *application)
{
    struct events_reader reader = {context, "an application"};
    const struct json_value *systems = NULL;
    bool good = events_shape(reader, object, 3) && events_name(reader, object, "name", &application->name) &&
                events_list(reader, object, "systems", &systems);
    application->system_count = good ? systems->count : 0;
    application->systems = events_zeroed(context->arena, application->system_count, sizeof *application->systems);
    for (size_t index = 0; good && index < application->system_count; index++) {
        good = read_system(context, systems->items[index], &application->systems[index]);
    }
    return good;
}

static bool read_application(struct judge_context *context, const struct json_value *object, struct events_application *application)
{
    struct events_reader reader = {context, "an application"};
    const struct json_value *routes = NULL;
    bool good = read_systems(context, object, application) && events_list(reader, object, "routes", &routes);
    application->route_count = good ? routes->count : 0;
    application->routes = events_zeroed(context->arena, application->route_count, sizeof *application->routes);
    for (size_t index = 0; good && index < application->route_count; index++) {
        good = read_route(reader, routes->items[index], &application->routes[index]);
    }
    return good;
}

bool events_read_applications(struct judge_context *context, const struct json_value *list, struct events_document *document)
{
    document->application_count = list->count;
    document->applications = events_zeroed(context->arena, list->count, sizeof *document->applications);
    bool good = true;
    for (size_t index = 0; good && index < list->count; index++) {
        good = read_application(context, list->items[index], &document->applications[index]);
    }
    return good;
}
