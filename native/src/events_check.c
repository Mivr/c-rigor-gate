#include "events.h"

static const long long wiring_schema = 1;

static bool runtime_catalog(struct events_place *place)
{
    const struct events_catalog *runtime = NULL;
    enum events_catalog_state state = events_catalog_named(place->world, text_of("rt"), &runtime);
    if (state == EVENTS_CATALOG_BROKEN) {
        return false;
    }
    if (state != EVENTS_CATALOG_READ || runtime->scope != EVENTS_SCOPE_RUNTIME) {
        events_unreadable(place, state == EVENTS_CATALOG_FAULTY ? "catalog-faulty" : "catalog-missing", text_of("rt"));
        place->unreadable = true;
    }
    place->world->runtime = runtime;
    return true;
}

static bool build_application(struct events_place *place, struct events_application *application)
{
    if (!runtime_catalog(place)) {
        return false;
    }
    for (size_t index = 0; !place->unreadable && index < application->system_count; index++) {
        struct events_system *system = &application->systems[index];
        place->system = system;
        if (!events_build_catalogs(place, system)) {
            return false;
        }
        events_build_instances(place, system);
        if (!place->unreadable) {
            events_build_refs(place, system);
        }
    }
    place->system = NULL;
    if (!place->unreadable) {
        events_build_routes(place);
    }
    return true;
}

static void judge_application(struct events_place *place)
{
    for (size_t index = 0; index < place->application->system_count; index++) {
        place->system = &place->application->systems[index];
        events_check_crossings(place);
        events_check_links(place, index);
        events_check_reads(place);
        events_check_subscribers(place, index);
        events_check_bounds(place, index);
    }
    place->system = NULL;
    events_check_routes(place);
}

static bool finding_row(struct events_reader reader, const struct json_value *row, struct text *rule, struct text *object)
{
    if (!events_shape(reader, row, 3) || !events_name(reader, row, "rule", rule) || !events_name(reader, row, "object", object)) {
        return false;
    }
    const struct json_value *detail = json_get_literal(row, "detail");
    return (detail != NULL && detail->kind == JSON_STRING) || events_refuse(reader.context, reader.what, "has no detail text");
}

static bool scanner_findings(struct events_place *place, const struct json_value *findings)
{
    struct events_reader reader = {place->world->context, "a finding of the wiring scan"};
    bool good = true;
    for (size_t index = 0; good && index < findings->count; index++) {
        struct text rule = {NULL, 0};
        struct text object = {NULL, 0};
        good = finding_row(reader, findings->items[index], &rule, &object);
        if (good) {
            struct json_value *finding = events_finding(place, "wiring-unreadable");
            json_put_text(place->world->context->arena, finding, "form", rule);
            json_put_text(place->world->context->arena, finding, "detail", object);
        }
    }
    return good;
}

static bool read_document(struct judge_context *context, const struct json_value *wiring, struct events_document *document)
{
    struct events_reader reader = {context, "a wiring scan"};
    const struct json_value *schema = wiring->kind == JSON_OBJECT ? json_get_literal(wiring, "schema") : NULL;
    const struct json_value *applications = NULL;
    const struct json_value *modules = NULL;
    if (schema == NULL || !json_number_equals(schema, wiring_schema)) {
        return events_refuse(context, reader.what, "is not of schema 1");
    }
    return events_shape(reader, wiring, 4) && events_list(reader, wiring, "applications", &applications) && events_list(reader, wiring, "modules", &modules) &&
           events_list(reader, wiring, "findings", &document->findings) && events_read_modules(context, modules, document) &&
           events_read_applications(context, applications, document);
}

static bool judge_document(struct events_world *world, const struct json_value *wiring, size_t *applications)
{
    struct events_document document = {NULL, 0, NULL, 0, NULL};
    struct events_place place = {world, &document, false, NULL, NULL};
    if (!read_document(world->context, wiring, &document)) {
        return false;
    }
    *applications += document.application_count;
    if (document.findings->count > 0) {
        return scanner_findings(&place, document.findings);
    }
    bool good = true;
    for (size_t index = 0; good && index < document.application_count; index++) {
        place.application = &document.applications[index];
        place.unreadable = false;
        good = build_application(&place, &document.applications[index]);
        if (good && !place.unreadable) {
            judge_application(&place);
        }
    }
    return good;
}

static bool inputs_shaped(const struct json_value *wirings, const struct json_value *scans)
{
    return wirings == NULL || (wirings->kind == JSON_ARRAY && scans != NULL && scans->kind == JSON_OBJECT);
}

bool events_check(struct judge_context *context, const struct json_value *wirings, const struct json_value *scans)
{
    size_t applications = 0;
    size_t documents = wirings == NULL ? 0 : wirings->count;
    if (!inputs_shaped(wirings, scans)) {
        return events_refuse(context, "the wiring scans", "are not a list, or the catalog scans not a table");
    }
    struct events_world world = {context, scans, NULL, 0, NULL};
    world.catalogs = events_zeroed(context->arena, documents == 0 ? 0 : scans->count, sizeof *world.catalogs);
    bool good = true;
    for (size_t index = 0; good && index < documents; index++) {
        good = judge_document(&world, wirings->items[index], &applications);
    }
    if (good && applications == 0) {
        judge_finding(context, "no-event-application", SEVERITY_INFO);
    }
    return good;
}
