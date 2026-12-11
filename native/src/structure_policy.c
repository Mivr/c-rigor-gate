#include "structure_judge.h"

#include "buffer.h"
#include "file_io.h"
#include "grade_policy.h"
#include "json_write.h"
#include "policy_tables.h"
#include "pyrepr.h"
#include "pyvalue.h"
#include "regex.h"
#include "toml_read.h"

static bool toml_problem(struct judge_context *context, struct text path, const struct failure *inner)
{
    if (!failure_is_value_error(inner)) {
        return failure_raise(context->failure, inner->kind, inner->message);
    }
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_text(&message, path);
    buffer_add_string(&message, " is not valid TOML: ");
    buffer_add_text(&message, inner->message);
    return judge_internal_error(context, buffer_text(&message));
}

static bool parse_policy(struct judge_context *context, struct text path, struct toml_input input, struct json_value **document)
{
    struct failure inner;
    failure_clear(&inner);
    return toml_parse_deeper(context->arena, input, document, &inner) || toml_problem(context, path, &inner);
}

static bool module_labels(struct judge_context *context, const struct json_value *document, struct text_set *listed)
{
    struct policy_tables tables;
    if (!policy_tables_read(context, document, &tables)) {
        return false;
    }
    struct text *labels = arena_allocate(context->arena, (tables.count + 1) * sizeof *labels);
    for (size_t i = 0; i < tables.count; i++) {
        labels[i] = tables.sorted[i].key;
    }
    return text_set_build(context->arena, labels, tables.count, listed);
}

static bool union_labels(struct judge_context *context, const struct json_value *document, struct text_set *allow)
{
    const struct json_value *global = json_get_literal(document, "global");
    if (global != NULL && global->kind != JSON_OBJECT) {
        return pyaccess_no_attribute(judge_access(context), global, "get");
    }
    const struct json_value *listed = global == NULL ? NULL : json_get_literal(global, "allow_unions");
    if (listed != NULL && !json_is_string_list(listed)) {
        return judge_internal_error(context, text_of("policy: [global] allow_unions must be a list of module labels"));
    }
    size_t count = listed == NULL ? 0 : listed->count;
    allow->items = arena_allocate(context->arena, (count + 1) * sizeof *allow->items);
    allow->count = 0;
    for (size_t i = 0; i < count; i++) {
        allow->items[allow->count++] = listed->items[i]->string;
    }
    text_sort(allow->items, allow->count);
    return true;
}

bool structure_grade_policy(struct judge_context *context, struct text_set *listed, struct text_set *allow)
{
    struct grade_policy_source source = {NULL, 1};
    struct json_value *document = NULL;
    return judge_path(context, "policy", &source.path) && grade_policy_load(context, source, &document) && module_labels(context, document, listed) &&
           union_labels(context, document, allow);
}

static bool add_canonical(struct judge_context *context, struct buffer *out, const struct json_value *value)
{
    struct text bytes;
    if (!json_canonical_bytes(context->arena, value, &bytes, context->failure)) {
        return false;
    }
    bytes.length -= bytes.length > 0 && bytes.bytes[bytes.length - 1] == '\n' ? 1 : 0;
    buffer_add_text(out, bytes);
    return true;
}

static struct json_value *union_list(struct judge_context *context, const struct structure_labels *built, const struct text_set *allow)
{
    struct text *strings = arena_allocate(context->arena, (built->count + 1) * sizeof *strings);
    size_t count = 0;
    for (size_t i = 0; i < built->count; i++) {
        if (built->items[i]->kind == JSON_STRING && text_set_has(allow, built->items[i]->string)) {
            strings[count++] = built->items[i]->string;
        }
    }
    text_sort(strings, count);
    struct json_value *list = json_new(context->arena, JSON_ARRAY);
    for (size_t i = 0; i < count; i++) {
        if (i == 0 || !text_equal(strings[i], strings[i - 1])) {
            json_append(context->arena, list, json_string(context->arena, strings[i]));
        }
    }
    return list;
}

static bool policy_text(struct judge_context *context, const struct structure_labels *built, const struct text_set *allow, struct text *text)
{
    struct buffer out;
    buffer_start(&out, context->arena);
    buffer_add(&out, "", 0);
    struct json_value *listed = union_list(context, built, allow);
    if (listed->count > 0) {
        buffer_add_string(&out, "[global]\nallow_unions = ");
        add_canonical(context, &out, listed);
        buffer_add_string(&out, "\n");
    }
    for (size_t i = 0; i < built->count; i++) {
        buffer_add_string(&out, listed->count > 0 || i > 0 ? "\n[module." : "[module.");
        if (!add_canonical(context, &out, built->items[i])) {
            return false;
        }
        buffer_add_string(&out, "]\n");
    }
    *text = buffer_text(&out);
    return true;
}

static bool check_modules(struct judge_context *context, const struct json_value *document, struct text_set *listed)
{
    struct regex label;
    regex_compile(context->arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &label);
    const struct json_value *tables = json_get_literal(document, "module");
    size_t count = tables == NULL || tables->kind != JSON_OBJECT ? 0 : tables->count;
    struct text *labels = arena_allocate(context->arena, (count + 1) * sizeof *labels);
    for (size_t i = 0; i < count; i++) {
        labels[i] = tables->members[i].key;
        if (!regex_fullmatch(&label, labels[i]) || tables->members[i].value->kind != JSON_OBJECT) {
            struct buffer message;
            buffer_start(&message, context->arena);
            buffer_add_string(&message, "policy: bad module ");
            pyrepr_text(&message, labels[i]);
            return judge_internal_error(context, buffer_text(&message));
        }
    }
    text_set_build(context->arena, labels, count, listed);
    return true;
}

bool structure_generated_policy(struct judge_context *context, const struct structure_labels *built, const struct text_set *allow,
                                struct text_set *listed)
{
    struct toml_input input = {{"", 0}, 0};
    struct json_value *document = NULL;
    return policy_text(context, built, allow, &input.bytes) && parse_policy(context, text_of("<structure policy>"), input, &document) &&
           check_modules(context, document, listed);
}

static bool refuse_key(struct judge_context *context, const char *message)
{
    return judge_internal_error(context, text_of(message));
}

static bool label_set(struct judge_context *context, const struct json_value *labels, struct text_set *set)
{
    size_t count = labels == NULL ? 0 : labels->count;
    struct text *items = arena_allocate(context->arena, (count + 1) * sizeof *items);
    for (size_t i = 0; i < count; i++) {
        items[i] = labels->items[i]->string;
    }
    text_set_build(context->arena, items, count, set);
    return true;
}

static bool read_trusted(struct judge_context *context, const struct json_value *global, struct structure_policy *policy)
{
    const struct json_value *trusted = json_get_literal(global, "trusted");
    if (trusted != NULL && !json_is_string_list(trusted)) {
        return refuse_key(context, "policy: global.trusted must be a list of labels");
    }
    return label_set(context, trusted, &policy->trusted);
}

static bool read_cast_module(struct judge_context *context, const struct json_value *global, struct structure_policy *policy)
{
    const struct json_value *module = json_get_literal(global, "cast_module");
    policy->cast_module = text_of("");
    if (module == NULL) {
        return true;
    }
    if (!pyvalue_hashable(judge_access(context), module)) {
        return false;
    }
    if (module->kind != JSON_STRING || !text_set_has(&policy->listed, module->string)) {
        return refuse_key(context, "policy: global.cast_module must name a module listed in the policy");
    }
    policy->cast_module = module->string;
    return true;
}

static bool read_unions(struct judge_context *context, const struct json_value *global, struct structure_policy *policy)
{
    const struct json_value *unions = json_get_literal(global, "allow_unions");
    bool good = unions == NULL || json_is_string_list(unions);
    for (size_t i = 0; good && unions != NULL && i < unions->count; i++) {
        good = text_set_has(&policy->listed, unions->items[i]->string);
    }
    return good ? label_set(context, unions, &policy->allow_unions)
                : refuse_key(context, "policy: global.allow_unions must be a list of modules listed in the policy");
}

static bool read_global(struct judge_context *context, const struct json_value *document, struct structure_policy *policy)
{
    const struct json_value *global = json_get_literal(document, "global");
    if (global != NULL && global->kind != JSON_OBJECT) {
        return pyaccess_no_attribute(judge_access(context), global, "get");
    }
    return read_trusted(context, global, policy) && read_cast_module(context, global, policy) && read_unions(context, global, policy);
}


static bool is_word(struct text word)
{
    for (size_t i = 0; i < word.length; i++) {
        char byte = word.bytes[i];
        bool letter = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || byte == '_';
        if (!letter && !(i > 0 && byte >= '0' && byte <= '9')) {
            return false;
        }
    }
    return word.length > 0;
}

static bool is_callback_entry(struct text entry)
{
    for (size_t i = 0; i < entry.length; i++) {
        if (entry.bytes[i] == '.' || entry.bytes[i] == ':') {
            struct text owner = {entry.bytes, i};
            struct text name = {entry.bytes + i + 1, entry.length - i - 1};
            bool whole = entry.bytes[i] == '.' && name.length == 1 && name.bytes[0] == '*';
            return is_word(owner) && (is_word(name) || whole);
        }
    }
    return false;
}

static bool callback_list_ok(const struct json_value *listed)
{
    bool good = json_is_string_list(listed);
    for (size_t i = 0; good && i < listed->count; i++) {
        good = is_callback_entry(listed->items[i]->string);
    }
    return good;
}

static bool read_callbacks(struct judge_context *context, const struct json_value *document, const struct json_value **callbacks)
{
    const struct json_value *tables = json_get_literal(document, "module");
    struct json_value *found = json_new(context->arena, JSON_OBJECT);
    *callbacks = found;
    for (size_t i = 0; tables != NULL && tables->kind == JSON_OBJECT && i < tables->count; i++) {
        const struct json_member *module = &tables->members[i];
        struct json_value *listed = module->value->kind == JSON_OBJECT ? json_get_literal(module->value, "callbacks") : NULL;
        if (listed != NULL && !callback_list_ok(listed)) {
            return refuse_key(context, "policy: a module's callbacks must be a list of \"tag.field\" or \"function:parameter\"");
        }
        if (listed != NULL) {
            json_put(context->arena, found, module->key, listed);
        }
    }
    return true;
}

bool structure_grade_callbacks(struct judge_context *context, const struct json_value **callbacks)
{
    struct grade_policy_source source = {NULL, 1};
    struct json_value *document = NULL;
    return judge_path(context, "policy", &source.path) && grade_policy_load(context, source, &document) && read_callbacks(context, document, callbacks);
}

bool structure_policy_read(struct judge_context *context, const char *path, struct structure_policy *policy)
{
    struct toml_input input = {{"", 0}, 0};
    struct json_value *document = NULL;
    if (!file_read(context->arena, path, &input.bytes, context->failure) || !parse_policy(context, text_of(path), input, &document)) {
        return false;
    }
    const struct json_value *tables = json_get_literal(document, "module");
    if (tables != NULL && tables->kind != JSON_OBJECT) {
        return refuse_key(context, "policy: [module] must be a table of tables");
    }
    return check_modules(context, document, &policy->listed) && read_global(context, document, policy) &&
           read_callbacks(context, document, &policy->callbacks);
}
