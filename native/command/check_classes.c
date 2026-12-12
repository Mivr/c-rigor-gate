#include "check_classes.h"

#include "pycheck.h"
#include "pyrepr.h"
#include "toml_read.h"

struct kind_label {
    const char *kind;
    const char *label;
    int strength;
};

static const struct kind_label kind_labels[] = {{"rule", "removed", 3}, {"analysis", "proved", 3}, {"measure", "measured", 2}, {"test", "tested", 1}};
enum { KIND_COUNT = sizeof kind_labels / sizeof kind_labels[0] };

const char *check_classes_label(struct text kind)
{
    for (size_t i = 0; i < KIND_COUNT; i++) {
        if (text_is(kind, kind_labels[i].kind)) {
            return kind_labels[i].label;
        }
    }
    return NULL;
}

int check_classes_strength(struct text label)
{
    for (size_t i = 0; i < KIND_COUNT; i++) {
        if (text_is(label, kind_labels[i].label)) {
            return kind_labels[i].strength;
        }
    }
    return 0;
}

static bool is_digits(struct text value, size_t from)
{
    for (size_t i = from; i < value.length; i++) {
        if (value.bytes[i] < '0' || value.bytes[i] > '9') {
            return false;
        }
    }
    return true;
}

bool check_classes_is_class_id(struct text value)
{
    size_t letters = 0;
    while (letters < value.length && value.bytes[letters] >= 'A' && value.bytes[letters] <= 'Z') {
        letters++;
    }
    if (letters == 0 || letters + 3 > value.length || value.bytes[letters] != '-') {
        return false;
    }
    size_t digits = value.length - letters - 1;
    return digits >= 2 && digits <= 3 && is_digits(value, letters + 1);
}

static const char *scoped_claim_problem(const struct json_member *member, const struct json_value *classes, const char *label)
{
    static const char *const keys[] = {"label", "scope"};
    const struct json_value *claim = member->value;
    if (!check_classes_is_class_id(member->key)) {
        return "not a class id: ";
    }
    if (json_get(classes, member->key) != NULL) {
        return "claims a class both scoped and unscoped: ";
    }
    if (claim->kind != JSON_OBJECT || !pycheck_exact_keys(claim, (struct name_list){keys, 2})) {
        return "a scoped claim has exactly the keys label and scope: ";
    }
    const struct json_value *claimed = json_get_literal(claim, "label");
    const struct json_value *scope = json_get_literal(claim, "scope");
    if (claimed->kind != JSON_STRING || !text_is(claimed->string, label)) {
        return "the label of a scoped claim is the one its kind allows: ";
    }
    return scope->kind == JSON_STRING && scope->string.length > 0 ? NULL : "a scoped claim needs a scope text: ";
}

const char *check_classes_scoped_problem(const struct json_value *scoped, const struct json_value *classes, const char *label, struct text *where)
{
    *where = text_of("");
    if (scoped->kind != JSON_OBJECT || scoped->count == 0) {
        return "scoped is a table of at least one claim";
    }
    for (size_t i = 0; i < scoped->count; i++) {
        const char *problem = scoped_claim_problem(&scoped->members[i], classes, label);
        if (problem != NULL) {
            *where = scoped->members[i].key;
            return problem;
        }
    }
    return NULL;
}

static bool refuse(struct pyaccess access, struct text key, const char *why, struct text what)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, "check-classes.toml: ");
    if (key.length > 0) {
        buffer_add_string(&message, "check ");
        pyrepr_text(&message, key);
        buffer_add_string(&message, ": ");
    }
    buffer_add_string(&message, why);
    buffer_add_text(&message, what);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static bool parse_toml(struct pyaccess access, struct text bytes, struct json_value **document)
{
    struct failure inner;
    failure_clear(&inner);
    if (toml_parse(access.arena, bytes, document, &inner)) {
        return true;
    }
    if (!failure_is_value_error(&inner)) {
        return failure_raise(access.failure, inner.kind, inner.message);
    }
    return refuse(access, text_of(""), "not valid TOML: ", inner.message);
}

static bool check_top(struct pyaccess access, const struct json_value *document)
{
    static const char *const keys[] = {"schema", "check"};
    if (document->kind != JSON_OBJECT || !pycheck_exact_keys(document, (struct name_list){keys, 2})) {
        return refuse(access, text_of(""), "the keys are exactly schema and check", text_of(""));
    }
    if (!json_is_integer(json_get_literal(document, "schema")) || !json_number_equals(json_get_literal(document, "schema"), 1)) {
        return refuse(access, text_of(""), "schema must be 1", text_of(""));
    }
    return json_get_literal(document, "check")->kind == JSON_OBJECT || refuse(access, text_of(""), "check must be a table", text_of(""));
}

static bool check_labels(struct pyaccess access, struct text key, const struct json_value *classes, const char *label)
{
    for (size_t i = 0; i < classes->count; i++) {
        const struct json_member *member = &classes->members[i];
        if (!check_classes_is_class_id(member->key)) {
            return refuse(access, key, "not a class id: ", member->key);
        }
        if (member->value->kind != JSON_STRING || !text_is(member->value->string, label)) {
            return refuse(access, key, "its kind allows only the label ", text_of(label));
        }
    }
    return true;
}

static bool has_entry_keys(const struct json_value *value)
{
    static const char *const keys[] = {"kind", "applies", "nothing", "classes", "scoped"};
    if (value->kind != JSON_OBJECT) {
        return false;
    }
    size_t count = json_get_literal(value, "scoped") == NULL ? 4 : 5;
    return pycheck_exact_keys(value, (struct name_list){keys, count});
}

static bool check_scoped(struct pyaccess access, const struct check_entry *entry, const char *label)
{
    struct text where = text_of("");
    const char *problem = entry->scoped == NULL ? NULL : check_classes_scoped_problem(entry->scoped, entry->classes, label, &where);
    return problem == NULL || refuse(access, entry->key, problem, where);
}

static bool read_entry(struct pyaccess access, const struct json_member *member, struct check_entry *entry)
{
    const struct json_value *value = member->value;
    if (!has_entry_keys(value)) {
        return refuse(access, member->key, "the keys are exactly kind, applies, nothing and classes, and scoped when it claims a class in part", text_of(""));
    }
    const struct json_value *kind = json_get_literal(value, "kind");
    const struct json_value *applies = json_get_literal(value, "applies");
    const char *label = kind->kind == JSON_STRING ? check_classes_label(kind->string) : NULL;
    if (label == NULL) {
        return refuse(access, member->key, "kind is one of rule, analysis, measure and test", text_of(""));
    }
    if (applies->kind != JSON_STRING || applies->string.length == 0 || !json_is_string_list(json_get_literal(value, "nothing"))) {
        return refuse(access, member->key, "applies is a text and nothing a list of rules", text_of(""));
    }
    *entry = (struct check_entry){member->key, kind->string, applies->string, json_get_literal(value, "nothing"), json_get_literal(value, "classes"),
                                  json_get_literal(value, "scoped")};
    return (entry->classes->kind == JSON_OBJECT || refuse(access, member->key, "classes must be a table", text_of(""))) &&
           check_labels(access, member->key, entry->classes, label) && check_scoped(access, entry, label);
}

static bool read_entries(struct pyaccess access, const struct json_value *checks, struct check_entry *entries)
{
    for (size_t i = 0; i < checks->count; i++) {
        if (!read_entry(access, &checks->members[i], &entries[i])) {
            return false;
        }
    }
    return true;
}

static bool match_order(struct pyaccess access, const struct json_value *checks, const struct check_entry *entries, struct check_table *table)
{
    for (size_t i = 0; i < table->count; i++) {
        struct text gate = table->entries[i].key;
        size_t found = 0;
        while (found < checks->count && !text_equal(checks->members[found].key, gate)) {
            found++;
        }
        if (found == checks->count) {
            return refuse(access, text_of(""), "no check for the gate ", gate);
        }
        table->entries[i] = entries[found];
    }
    return true;
}

bool check_classes_parse(struct pyaccess access, struct text bytes, const struct gate_order *order, struct check_table *table)
{
    struct json_value *document = NULL;
    if (!parse_toml(access, bytes, &document) || !check_top(access, document)) {
        return false;
    }
    const struct json_value *checks = json_get_literal(document, "check");
    struct check_entry *entries = arena_allocate(access.arena, (checks->count + 1) * sizeof *entries);
    table->count = order->count;
    table->entries = arena_allocate(access.arena, (order->count + 1) * sizeof *table->entries);
    for (size_t i = 0; i < order->count; i++) {
        table->entries[i].key = order->items[i];
    }
    return read_entries(access, checks, entries) && match_order(access, checks, entries, table);
}
