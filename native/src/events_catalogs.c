#include "events.h"

static const long long scan_schema = 5;

static bool read_flag(struct events_reader reader, const struct json_value *entry, const char *key, const char *const values[2])
{
    struct text value = {NULL, 0};
    if (!events_name(reader, entry, key, &value)) {
        return false;
    }
    if (!text_is(value, values[0]) && !text_is(value, values[1])) {
        return events_refuse(reader.context, reader.what, "has an entry whose border or use is not one of its two words");
    }
    return true;
}

static bool read_entry(struct events_reader reader, const struct json_value *object, size_t index, struct events_entry *entry)
{
    static const char *const borders[2] = {"internal", "external"};
    static const char *const uses[2] = {"recorded-only", "consumed"};
    unsigned long long position = 0;
    unsigned long long fixed = 0;
    unsigned long long tail = 0;
    if (!events_count(reader, object, "index", &position) || !events_name(reader, object, "name", &entry->name) ||
        !read_flag(reader, object, "border", borders) || !read_flag(reader, object, "use", uses) ||
        !events_count(reader, object, "fixed_bytes", &fixed) || !events_count(reader, object, "tail_max_bytes", &tail)) {
        return false;
    }
    if (position != index) {
        return events_refuse(reader.context, reader.what, "has an entry out of its index order");
    }
    entry->internal = json_is_string(json_get_literal(object, "border"), borders[0]);
    entry->recorded_only = json_is_string(json_get_literal(object, "use"), uses[0]);
    entry->record_bytes = EVENTS_RECORD_BYTES + (fixed + tail + EVENTS_ALIGN - 1) / EVENTS_ALIGN * EVENTS_ALIGN;
    return true;
}

static bool read_entries(struct events_reader reader, const struct json_value *scan, struct events_catalog *catalog)
{
    const struct json_value *entries = NULL;
    bool good = events_list(reader, scan, "entries", &entries);
    catalog->count = good ? entries->count : 0;
    catalog->entries = events_zeroed(reader.context->arena, catalog->count, sizeof *catalog->entries);
    for (size_t index = 0; good && index < catalog->count; index++) {
        catalog->entries[index].catalog = catalog->name;
        good = read_entry(reader, entries->items[index], index, &catalog->entries[index]);
    }
    return good;
}

bool events_read_catalog(struct judge_context *context, const struct json_value *scan, struct events_catalog *catalog)
{
    struct events_reader reader = {context, "a catalog scan"};
    const struct json_value *schema = scan->kind == JSON_OBJECT ? json_get_literal(scan, "schema") : NULL;
    unsigned long long scope = 0;
    if (schema == NULL || !json_number_equals(schema, scan_schema)) {
        return events_refuse(context, reader.what, "is not of schema 5");
    }
    bool good = events_name(reader, scan, "name", &catalog->name) && events_count(reader, scan, "scope", &scope) &&
                read_entries(reader, scan, catalog);
    catalog->scope = (size_t)scope;
    return good;
}

static const struct events_catalog *already_read(const struct events_world *world, struct text name)
{
    for (size_t index = 0; index < world->catalog_count; index++) {
        if (text_equal(world->catalogs[index].name, name)) {
            return &world->catalogs[index];
        }
    }
    return NULL;
}

static enum events_catalog_state read_new(struct events_world *world, const struct json_value *scan, struct text name)
{
    struct events_reader reader = {world->context, "a catalog scan"};
    const struct json_value *findings = NULL;
    struct events_catalog *read = &world->catalogs[world->catalog_count];
    if (!events_list(reader, scan, "findings", &findings)) {
        return EVENTS_CATALOG_BROKEN;
    }
    if (findings->count > 0) {
        return EVENTS_CATALOG_FAULTY;
    }
    if (!events_read_catalog(world->context, scan, read)) {
        return EVENTS_CATALOG_BROKEN;
    }
    if (!text_equal(read->name, name)) {
        events_refuse(world->context, reader.what, "does not carry the name it is listed under");
        return EVENTS_CATALOG_BROKEN;
    }
    world->catalog_count++;
    return EVENTS_CATALOG_READ;
}

enum events_catalog_state events_catalog_named(struct events_world *world, struct text name, const struct events_catalog **catalog)
{
    const struct json_value *scan = json_get(world->scans, name);
    *catalog = already_read(world, name);
    if (*catalog != NULL || scan == NULL) {
        return *catalog != NULL ? EVENTS_CATALOG_READ : EVENTS_CATALOG_MISSING;
    }
    enum events_catalog_state state = read_new(world, scan, name);
    if (state == EVENTS_CATALOG_READ) {
        *catalog = &world->catalogs[world->catalog_count - 1];
    }
    return state;
}

size_t events_scope_of(size_t kind)
{
    return kind / EVENTS_SCOPE_KINDS;
}

static const struct events_catalog *subsystem_catalog(const struct events_system *system, size_t scope)
{
    for (size_t index = 0; index < system->subsystem_count; index++) {
        if (system->subsystems[index].catalog->scope == scope) {
            return system->subsystems[index].catalog;
        }
    }
    return NULL;
}

const struct events_entry *events_kind_entry(const struct events_place *place, size_t kind)
{
    size_t scope = events_scope_of(kind);
    size_t index = kind % EVENTS_SCOPE_KINDS;
    const struct events_catalog *catalog = NULL;
    if (scope == EVENTS_SCOPE_RUNTIME) {
        catalog = place->world->runtime;
    } else if (scope == EVENTS_SCOPE_FOREIGN) {
        catalog = place->system->foreign;
    } else if (scope >= EVENTS_SCOPE_FIRST_SUBSYSTEM && scope <= EVENTS_SCOPE_LAST_SUBSYSTEM) {
        catalog = subsystem_catalog(place->system, scope);
    }
    return catalog == NULL || index >= catalog->count ? NULL : &catalog->entries[index];
}

size_t events_instance_scope(const struct events_system *system, const struct events_instance *instance)
{
    if (instance->subsystem >= system->subsystem_count) {
        return EVENTS_KIND_LIMIT;
    }
    return system->subsystems[instance->subsystem].catalog->scope;
}
