#include "wiring.h"

static const long long wiring_schema = 1;

static struct text text_member(const struct json_value *finding, const char *key)
{
    const struct json_value *value = json_get_literal(finding, key);
    return value != NULL && value->kind == JSON_STRING ? value->string : text_of("");
}

static struct json_value *plain_finding(struct arena *arena, const struct json_value *finding)
{
    struct json_value *plain = json_new(arena, JSON_OBJECT);
    struct text object = text_member(finding, "entry");
    struct text detail = text_member(finding, "detail");
    object = object.length > 0 ? object : text_member(finding, "field");
    json_put_literal(arena, plain, "rule", json_string(arena, text_member(finding, "rule")));
    json_put_literal(arena, plain, "object", json_string(arena, object.length > 0 ? object : text_of("unit")));
    json_put_literal(arena, plain, "detail", json_string(arena, detail.length > 0 ? detail : text_member(finding, "field")));
    return plain;
}

static struct json_value *applications(struct wiring_scan *scan)
{
    const struct wiring_object *objects = scan->objects.items;
    struct json_value *list = json_new(scan->catalog.work.arena, JSON_ARRAY);
    for (size_t index = 0; index < scan->objects.count; index++) {
        struct json_value *application = objects[index].kind == WIRING_APPLICATION ? wiring_application_json(scan, &objects[index]) : NULL;
        if (application != NULL) {
            json_append(scan->catalog.work.arena, list, application);
        }
    }
    return list;
}

struct json_value *wiring_document(struct wiring_scan *scan)
{
    struct arena *arena = scan->catalog.work.arena;
    struct json_value *document = json_new(arena, JSON_OBJECT);
    struct json_value *read = applications(scan);
    struct json_value *findings = json_new(arena, JSON_ARRAY);
    if (scan->catalog.findings->count > 0) {
        read = json_new(arena, JSON_ARRAY);
        scan->modules = json_new(arena, JSON_ARRAY);
    }
    for (size_t index = 0; index < scan->catalog.findings->count; index++) {
        json_append(arena, findings, plain_finding(arena, scan->catalog.findings->items[index]));
    }
    json_put_literal(arena, document, "schema", json_integer(arena, wiring_schema));
    json_put_literal(arena, document, "applications", read);
    json_put_literal(arena, document, "modules", scan->modules);
    json_put_literal(arena, document, "findings", findings);
    return document;
}
