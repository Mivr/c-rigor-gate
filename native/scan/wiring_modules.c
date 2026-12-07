#include "wiring.h"

static const unsigned long long kind_limit = 65535;

static bool put_kind(struct wiring_reader *reader, size_t member, struct json_value *row)
{
    unsigned long long kind = 0;
    if (reader == NULL || !wiring_read_number(reader, member, kind_limit, &kind)) {
        return false;
    }
    json_put_literal(reader->scan->catalog.work.arena, row, "kind", json_integer(reader->scan->catalog.work.arena, (long long)kind));
    return true;
}

static struct json_value *emit_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row)
{
    struct wiring_reader *reader = wiring_row_open(scan, array, row);
    unsigned long long most = 0;
    struct json_value *emit = json_new(scan->catalog.work.arena, JSON_OBJECT);
    if (!put_kind(reader, EMIT_KIND, emit) || !wiring_read_number(reader, EMIT_MOST, kind_limit, &most)) {
        return NULL;
    }
    json_put_literal(scan->catalog.work.arena, emit, "most", json_integer(scan->catalog.work.arena, (long long)most));
    return emit;
}

static struct json_value *fold_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row)
{
    struct json_value *fold = json_new(scan->catalog.work.arena, JSON_OBJECT);
    return put_kind(wiring_row_open(scan, array, row), 0, fold) ? fold : NULL;
}

static struct json_value *read_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row)
{
    struct wiring_reader *reader = wiring_row_open(scan, array, row);
    struct text selector = {"", 0};
    struct json_value *read = json_new(scan->catalog.work.arena, JSON_OBJECT);
    if (reader == NULL || !wiring_read_string(reader, 0, &selector)) {
        return NULL;
    }
    json_put_literal(scan->catalog.work.arena, read, "selector", json_string(scan->catalog.work.arena, selector));
    return read;
}

typedef struct json_value *row_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row);

static struct json_value *handler_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row);
static struct json_value *selector_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row);

static bool put_rows(struct wiring_reader *reader, size_t member, enum wiring_kind kind, struct json_value *owner)
{
    static row_json *const builders[WIRING_KINDS] = {[WIRING_EMITS] = emit_json,       [WIRING_FOLDS] = fold_json,        [WIRING_READS] = read_json,
                                                    [WIRING_HANDLERS] = handler_json, [WIRING_SELECTORS] = selector_json};
    static const char *const keys[WIRING_KINDS] = {[WIRING_EMITS] = "emits",       [WIRING_FOLDS] = "folds",        [WIRING_READS] = "reads",
                                                   [WIRING_HANDLERS] = "handlers", [WIRING_SELECTORS] = "selectors"};
    struct arena *arena = reader->scan->catalog.work.arena;
    struct wiring_array array;
    struct json_value *list = json_new(arena, JSON_ARRAY);
    if (!wiring_read_array(reader, member, kind, &array)) {
        return false;
    }
    for (size_t row = 0; row < array.rows.count; row++) {
        struct json_value *item = builders[kind](reader->scan, &array, row);
        if (item == NULL) {
            return false;
        }
        json_append(arena, list, item);
    }
    json_put_literal(arena, owner, keys[kind], list);
    return true;
}

static struct json_value *handler_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row)
{
    struct wiring_reader *reader = wiring_row_open(scan, array, row);
    struct json_value *handler = json_new(scan->catalog.work.arena, JSON_OBJECT);
    bool good = put_kind(reader, HANDLER_KIND, handler) && put_rows(reader, HANDLER_EMITS, WIRING_EMITS, handler);
    return good ? handler : NULL;
}

static struct json_value *selector_json(struct wiring_scan *scan, const struct wiring_array *array, size_t row)
{
    struct wiring_reader *reader = wiring_row_open(scan, array, row);
    struct text name = {"", 0};
    struct json_value *selector = json_new(scan->catalog.work.arena, JSON_OBJECT);
    if (reader == NULL || !wiring_read_string(reader, SELECTOR_NAME, &name)) {
        return NULL;
    }
    json_put_literal(scan->catalog.work.arena, selector, "name", json_string(scan->catalog.work.arena, name));
    return put_rows(reader, SELECTOR_FOLDS, WIRING_FOLDS, selector) ? selector : NULL;
}

static bool module_body(struct wiring_reader *reader, struct json_value *module)
{
    struct arena *arena = reader->scan->catalog.work.arena;
    struct text name = {"", 0};
    struct json_value *slots = NULL;
    if (!wiring_read_string(reader, MODULE_NAME, &name)) {
        return false;
    }
    json_put_literal(arena, module, "object", json_string(arena, reader->object->name));
    json_put_literal(arena, module, "name", json_string(arena, name));
    bool good = put_rows(reader, MODULE_HANDLERS, WIRING_HANDLERS, module) && put_rows(reader, MODULE_SELECTORS, WIRING_SELECTORS, module) &&
                put_rows(reader, MODULE_READS, WIRING_READS, module) && wiring_read_slots(reader, MODULE_SLOTS, &slots);
    if (good) {
        json_put_literal(arena, module, "slots", slots);
    }
    return good;
}

struct json_value *wiring_module_json(struct wiring_scan *scan, const struct wiring_object *module)
{
    struct wiring_reader *reader = wiring_reader_new(scan, module, WIRING_MODULE);
    struct json_value *json = json_new(scan->catalog.work.arena, JSON_OBJECT);
    return reader != NULL && module_body(reader, json) ? json : NULL;
}
