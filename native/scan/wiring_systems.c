#include "wiring.h"

static const unsigned long long number_limit = 65535;
static const unsigned long long bytes_limit = 4294967295ULL;

static bool put_number(struct wiring_reader *reader, size_t member, const char *key, struct json_value *owner)
{
    struct arena *arena = reader->scan->catalog.work.arena;
    unsigned long long value = 0;
    unsigned long long limit = text_is(text_of(key), "step_bytes") ? bytes_limit : number_limit;
    if (!wiring_read_number(reader, member, limit, &value)) {
        return false;
    }
    json_put_literal(arena, owner, key, json_integer(arena, (long long)value));
    return true;
}

static bool put_name(struct wiring_reader *reader, size_t member, struct json_value *owner)
{
    struct text name = {"", 0};
    if (!wiring_read_string(reader, member, &name)) {
        return false;
    }
    json_put_literal(reader->scan->catalog.work.arena, owner, "name", json_string(reader->scan->catalog.work.arena, name));
    return true;
}

static bool note_module(struct wiring_scan *scan, const struct wiring_object *module)
{
    const struct wiring_object *const *read = scan->modules_read.items;
    for (size_t index = 0; index < scan->modules_read.count; index++) {
        if (read[index] == module) {
            return true;
        }
        if (text_equal(read[index]->name, module->name)) {
            wiring_finding(scan, "module-name-twice", module->name, text_of(""));
            return false;
        }
    }
    const struct wiring_object **added = list_add(scan->catalog.work.arena, &scan->modules_read, sizeof *added);
    *added = module;
    struct json_value *json = wiring_module_json(scan, module);
    if (json != NULL) {
        json_append(scan->catalog.work.arena, scan->modules, json);
    }
    return json != NULL;
}

static struct json_value *row_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row)
{
    static const char *const keys[WIRING_KINDS][4] = {
        [WIRING_BINDS] = {"slot", "kind", NULL, NULL},
        [WIRING_KIND_REFS] = {"kind", NULL, NULL, NULL},
        [WIRING_ROUTES] = {"from", "from_kind", "into", "into_kind"},
    };
    struct wiring_reader *reader = wiring_row_open(scan, array, row);
    struct json_value *json = json_new(scan->catalog.work.arena, JSON_OBJECT);
    bool good = reader != NULL;
    for (size_t member = 0; good && member < 4 && keys[reader->kind][member] != NULL; member++) {
        good = put_number(reader, member, keys[reader->kind][member], json);
    }
    return good ? json : NULL;
}

static struct json_value *instance_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row);

static bool put_rows(struct wiring_reader *reader, size_t member, enum wiring_kind kind, struct json_value *list)
{
    struct wiring_array array;
    if (!wiring_read_array(reader, member, kind, &array)) {
        return false;
    }
    for (size_t row = 0; row < array.rows.count; row++) {
        struct json_value *item = kind == WIRING_INSTANCES ? instance_json(reader->scan, &array, row) : row_json(reader->scan, &array, row);
        if (item == NULL) {
            return false;
        }
        json_append(reader->scan->catalog.work.arena, list, item);
    }
    return true;
}

static struct json_value *put_list(struct wiring_reader *reader, struct json_value *owner, const char *key)
{
    struct json_value *list = json_new(reader->scan->catalog.work.arena, JSON_ARRAY);
    json_put_literal(reader->scan->catalog.work.arena, owner, key, list);
    return list;
}

static struct json_value *instance_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row)
{
    struct wiring_reader *reader = wiring_row_open(scan, array, row);
    const struct wiring_object *module = NULL;
    struct json_value *json = json_new(scan->catalog.work.arena, JSON_OBJECT);
    if (reader == NULL || !wiring_read_reference(reader, INSTANCE_MODULE, WIRING_MODULE, &module) || !note_module(scan, module)) {
        return NULL;
    }
    json_put_literal(scan->catalog.work.arena, json, "module", json_string(scan->catalog.work.arena, module->name));
    return put_rows(reader, INSTANCE_BINDS, WIRING_BINDS, put_list(reader, json, "binds")) ? json : NULL;
}

static struct json_value *subsystem_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row)
{
    struct wiring_reader *reader = wiring_row_open(scan, array, row);
    struct text catalog = {"", 0};
    struct json_value *json = json_new(scan->catalog.work.arena, JSON_OBJECT);
    if (reader == NULL || !put_name(reader, SUBSYSTEM_NAME, json) || !wiring_read_catalog(reader, SUBSYSTEM_CATALOG, &catalog)) {
        return NULL;
    }
    json_put_literal(scan->catalog.work.arena, json, "catalog", json_string(scan->catalog.work.arena, catalog));
    return put_rows(reader, SUBSYSTEM_INSTANCES, WIRING_INSTANCES, put_list(reader, json, "instances")) ? json : NULL;
}

static bool put_subsystems(struct wiring_reader *reader, struct json_value *owner)
{
    struct wiring_array array;
    struct json_value *list = put_list(reader, owner, "subsystems");
    if (!wiring_read_array(reader, SYSTEM_SUBSYSTEMS, WIRING_SUBSYSTEMS, &array)) {
        return false;
    }
    for (size_t row = 0; row < array.rows.count; row++) {
        struct json_value *item = subsystem_json(reader->scan, &array, row);
        if (item == NULL) {
            return false;
        }
        json_append(reader->scan->catalog.work.arena, list, item);
    }
    return true;
}

static bool put_foreign(struct wiring_reader *reader, struct json_value *owner)
{
    struct arena *arena = reader->scan->catalog.work.arena;
    struct text name = {"", 0};
    if (wiring_is_null(reader, SYSTEM_FOREIGN)) {
        json_put_literal(arena, owner, "foreign", json_new(arena, JSON_NULL));
        return true;
    }
    if (!wiring_read_catalog(reader, SYSTEM_FOREIGN, &name)) {
        return false;
    }
    json_put_literal(arena, owner, "foreign", json_string(arena, name));
    return true;
}

static struct json_value *system_json(struct wiring_scan *scan, const struct wiring_object *system)
{
    struct wiring_reader *reader = wiring_reader_new(scan, system, WIRING_SYSTEM);
    struct json_value *json = json_new(scan->catalog.work.arena, JSON_OBJECT);
    bool good = reader != NULL && put_name(reader, SYSTEM_NAME, json) && put_number(reader, SYSTEM_STEP_BYTES, "step_bytes", json) &&
                put_foreign(reader, json) && put_subsystems(reader, json) &&
                put_rows(reader, SYSTEM_SHARED, WIRING_INSTANCES, put_list(reader, json, "shared")) &&
                put_rows(reader, SYSTEM_INPUTS, WIRING_KIND_REFS, put_list(reader, json, "inputs")) &&
                put_rows(reader, SYSTEM_OUTLETS, WIRING_KIND_REFS, put_list(reader, json, "outlets"));
    return good ? json : NULL;
}

static bool put_systems(struct wiring_reader *reader, struct json_value *owner)
{
    struct wiring_array array;
    struct json_value *list = put_list(reader, owner, "systems");
    if (!wiring_read_array(reader, APPLICATION_SYSTEMS, WIRING_SYSTEMS, &array)) {
        return false;
    }
    const struct catalog_span *elements = array.rows.items;
    struct wiring_reader *element = arena_allocate(reader->scan->catalog.work.arena, sizeof *element);
    *element = (struct wiring_reader){reader->scan, array.object, WIRING_SYSTEMS, {{0, 0}}, {true}};
    for (size_t row = 0; row < array.rows.count; row++) {
        const struct wiring_object *system = NULL;
        element->spans[0] = elements[row];
        struct json_value *item = wiring_read_reference(element, 0, WIRING_SYSTEM, &system) ? system_json(reader->scan, system) : NULL;
        if (item == NULL) {
            return false;
        }
        json_append(reader->scan->catalog.work.arena, list, item);
    }
    return true;
}

struct json_value *wiring_application_json(struct wiring_scan *scan, const struct wiring_object *application)
{
    struct wiring_reader *reader = wiring_reader_new(scan, application, WIRING_APPLICATION);
    struct json_value *json = json_new(scan->catalog.work.arena, JSON_OBJECT);
    bool good = reader != NULL && put_name(reader, APPLICATION_NAME, json) && put_systems(reader, json) &&
                put_rows(reader, APPLICATION_ROUTES, WIRING_ROUTES, put_list(reader, json, "routes"));
    return good ? json : NULL;
}
