#include "verdict_checks.h"

#include "buffer.h"

static bool is_listed(const struct json_value *list, const struct json_value *rule)
{
    for (size_t i = 0; rule != NULL && rule->kind == JSON_STRING && i < list->count; i++) {
        if (text_equal(list->items[i]->string, rule->string)) {
            return true;
        }
    }
    return false;
}

static const struct json_value *nothing_finding(const struct check_entry *entry, const struct json_value *document)
{
    const struct json_value *findings = json_get_literal(document, "findings");
    for (size_t i = 0; i < findings->count; i++) {
        const struct json_value *finding = findings->items[i];
        if (json_is_string(json_get_literal(finding, "severity"), "info") && is_listed(entry->nothing, json_get_literal(finding, "rule"))) {
            return finding;
        }
    }
    return NULL;
}

static struct json_value *fact_of(struct arena *arena, const struct json_value *finding)
{
    const struct json_value *role = json_get_literal(finding, "role");
    struct buffer fact;
    buffer_start(&fact, arena);
    buffer_add_text(&fact, json_get_literal(finding, "rule")->string);
    if (role != NULL && role->kind == JSON_STRING) {
        buffer_add_string(&fact, " role ");
        buffer_add_text(&fact, role->string);
    }
    return json_string(arena, buffer_text(&fact));
}

static void put_applies(struct arena *arena, struct json_value *record, const struct check_entry *entry, const struct json_value *document)
{
    const struct json_value *finding = document == NULL ? NULL : nothing_finding(entry, document);
    const char *applies = document == NULL ? "unknown" : finding != NULL ? "no" : "yes";
    struct json_value *fact = document == NULL ? json_literal(arena, "not run") : finding != NULL ? fact_of(arena, finding)
                                                                                                    : json_string(arena, entry->applies);
    json_put_literal(arena, record, "applies", json_literal(arena, applies));
    json_put_literal(arena, record, "fact", fact);
}

struct json_value *verdict_checks_build(struct arena *arena, const struct check_table *table, const struct gate_documents *documents,
                                        const struct json_value *gates)
{
    struct json_value *checks = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < table->count; i++) {
        const struct check_entry *entry = &table->entries[i];
        struct json_value *record = json_new(arena, JSON_OBJECT);
        json_put_literal(arena, record, "key", json_string(arena, entry->key));
        json_put_literal(arena, record, "status", json_get_literal(gates->items[i], "status"));
        put_applies(arena, record, entry, documents->items[i]);
        json_put_literal(arena, record, "kind", json_string(arena, entry->kind));
        json_put_literal(arena, record, "classes", entry->classes);
        if (entry->scoped != NULL) {
            json_put_literal(arena, record, "scoped", entry->scoped);
        }
        json_append(arena, checks, record);
    }
    return checks;
}

static struct json_value *class_entry(struct arena *arena, struct json_value *map, struct text class_id)
{
    struct json_value *entry = json_get(map, class_id);
    if (entry == NULL) {
        entry = json_new(arena, JSON_OBJECT);
        json_put_literal(arena, entry, "label", json_literal(arena, "not-checked"));
        json_put_literal(arena, entry, "checks", json_new(arena, JSON_ARRAY));
        json_put(arena, map, class_id, entry);
    }
    return entry;
}

static bool counts(const struct json_value *record)
{
    return json_is_string(json_get_literal(record, "applies"), "yes") && json_is_string(json_get_literal(record, "status"), "PASS");
}

static void add_record(struct arena *arena, struct json_value *map, const struct json_value *record)
{
    const struct json_value *classes = json_get_literal(record, "classes");
    const struct json_value *scoped = json_get_literal(record, "scoped");
    for (size_t i = 0; i < classes->count; i++) {
        struct json_value *entry = class_entry(arena, map, classes->members[i].key);
        struct text label = classes->members[i].value->string;
        json_append(arena, json_get_literal(entry, "checks"), json_get_literal(record, "key"));
        if (counts(record) && check_classes_strength(label) > check_classes_strength(json_get_literal(entry, "label")->string)) {
            json_set_literal(arena, entry, "label", json_string(arena, label));
        }
    }
    for (size_t i = 0; scoped != NULL && i < scoped->count; i++) {
        json_append(arena, json_get_literal(class_entry(arena, map, scoped->members[i].key), "checks"), json_get_literal(record, "key"));
    }
}

static void raise_scoped(struct arena *arena, struct json_value *map, const struct json_value *record)
{
    const struct json_value *scoped = json_get_literal(record, "scoped");
    for (size_t i = 0; scoped != NULL && counts(record) && i < scoped->count; i++) {
        struct json_value *entry = json_get(map, scoped->members[i].key);
        const struct json_value *claim = scoped->members[i].value;
        struct text label = json_get_literal(claim, "label")->string;
        struct text current = json_get_literal(entry, "label")->string;
        bool open = json_get_literal(entry, "scope") != NULL || text_is(current, "not-checked");
        if (open && check_classes_strength(label) > check_classes_strength(current)) {
            json_set_literal(arena, entry, "label", json_string(arena, label));
            json_set_literal(arena, entry, "scope", json_get_literal(claim, "scope"));
        }
    }
}

struct json_value *verdict_checks_classes(struct arena *arena, const struct json_value *checks)
{
    struct json_value *map = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < checks->count; i++) {
        add_record(arena, map, checks->items[i]);
    }
    for (size_t i = 0; i < checks->count; i++) {
        raise_scoped(arena, map, checks->items[i]);
    }
    return map;
}
