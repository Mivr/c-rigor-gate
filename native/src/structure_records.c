#include "structure_data.h"

#include "buffer.h"
#include "pyrepr.h"

enum step_kind { STEP_CHOICE_REPR, STEP_CHOICE_LIST, STEP_FLAG, STEP_TEXT, STEP_STRING, STEP_LINE, STEP_MAYBE };
enum field { FIELD_NONE, FIELD_FILE, FIELD_KIND, FIELD_NAME, FIELD_FROM, FIELD_TARGET, FIELD_SCOPE, FIELD_LINKAGE };

struct record_step {
    enum step_kind kind;
    const char *key;
    const char *what;
    enum field field;
    const char *const *choices;
    size_t choice_count;
};

struct record_spec {
    const char *list;
    const char *what;
    const char *const *keys;
    size_t key_count;
    const struct record_step *steps;
    size_t step_count;
};

static const char *const cast_keys[] = {"file", "line", "kind", "from", "to"};
static const char *const union_keys[] = {"file", "line", "tagged"};
static const char *const effect_keys[] = {"file", "line", "kind"};
static const char *const name_keys[] = {"file", "line", "name", "kind", "scope", "linkage", "defined"};
static const char *const type_keys[] = {"file", "line", "name", "where", "type"};
static const char *const char_keys[] = {"file", "line", "context"};
static const char *const catalog_keys[] = {"file", "line", "object"};
static const char *const catalog_cast_keys[] = {"file", "line", "kind", "type"};
static const char *const use_keys[] = {"file", "line", "kind", "name"};
static const char *const link_keys[] = {"file", "line", "name", "kind", "defined", "type"};
static const char *const link_kinds[] = {"function", "object", "struct", "union", "enum", "typedef"};
static const char *const pointer_kinds[] = {"byte-to-object", "unrelated-object", "function-pointer", "pointer-to-integer",
                                            "integer-to-pointer", "unknown-pointer"};
static const char *const int_kinds[] = {"narrowing", "float-to-int", "to-enum", "to-bool", "unknown-int"};
static const char *const effect_kinds[] = {"multiple", "condition"};
static const char *const name_kinds[] = {"function", "object", "type", "tag", "enumerator", "member"};
static const char *const name_scopes[] = {"file", "block", "member"};
static const char *const name_linkages[] = {"external", "internal", "none"};
static const char *const type_wheres[] = {"member", "object", "param", "return", "typedef"};
static const char *const char_contexts[] = {"arithmetic", "comparison", "shift", "index", "conversion"};
static const char *const catalog_cast_kinds[] = {"cast", "size"};
static const char *const use_kinds[] = {"arithmetic", "array",  "call", "cast",          "field",     "global", "indirection", "literal", "member",
                                        "object",     "offset", "redeclaration", "reference", "size",   "type",        "typeof",  "union"};

static const struct record_step pointer_steps[] = {
    {STEP_CHOICE_REPR, "kind", "bad pointer cast kind ", FIELD_KIND, pointer_kinds, 6}, {STEP_TEXT, "file", "pointer cast file", FIELD_FILE, NULL, 0},
    {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0}, {STEP_TEXT, "from", "pointer cast from", FIELD_FROM, NULL, 0},
    {STEP_TEXT, "to", "pointer cast to", FIELD_TARGET, NULL, 0}};
static const struct record_step int_steps[] = {
    {STEP_CHOICE_REPR, "kind", "bad integer cast kind ", FIELD_KIND, int_kinds, 5}, {STEP_TEXT, "file", "integer cast file", FIELD_FILE, NULL, 0},
    {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0}, {STEP_TEXT, "from", "integer cast from", FIELD_FROM, NULL, 0},
    {STEP_TEXT, "to", "integer cast to", FIELD_TARGET, NULL, 0}};
static const struct record_step union_steps[] = {
    {STEP_FLAG, "tagged", "union tagged must be true or false", FIELD_NONE, NULL, 0}, {STEP_TEXT, "file", "union file", FIELD_FILE, NULL, 0},
    {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0}};
static const struct record_step effect_steps[] = {
    {STEP_CHOICE_LIST, "kind", "side effect kind", FIELD_KIND, effect_kinds, 2}, {STEP_TEXT, "file", "side effect file", FIELD_FILE, NULL, 0},
    {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0}};
static const struct record_step name_steps[] = {
    {STEP_CHOICE_LIST, "kind", "declared name kind", FIELD_KIND, name_kinds, 6},
    {STEP_CHOICE_LIST, "scope", "declared name scope", FIELD_SCOPE, name_scopes, 3},
    {STEP_CHOICE_LIST, "linkage", "declared name linkage", FIELD_LINKAGE, name_linkages, 3},
    {STEP_FLAG, "defined", "declared name defined must be true or false", FIELD_NONE, NULL, 0},
    {STEP_TEXT, "file", "name file", FIELD_FILE, NULL, 0}, {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0},
    {STEP_TEXT, "name", "name", FIELD_NAME, NULL, 0}};
static const struct record_step type_steps[] = {
    {STEP_CHOICE_LIST, "where", "declared type where", FIELD_KIND, type_wheres, 5}, {STEP_TEXT, "file", "type file", FIELD_FILE, NULL, 0},
    {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0}, {STEP_STRING, "name", "type name", FIELD_NAME, NULL, 0},
    {STEP_TEXT, "type", "type", FIELD_TARGET, NULL, 0}};
static const struct record_step char_steps[] = {
    {STEP_CHOICE_LIST, "context", "plain char context", FIELD_KIND, char_contexts, 5},
    {STEP_TEXT, "file", "plain char file", FIELD_FILE, NULL, 0}, {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0}};
static const struct record_step catalog_steps[] = {
    {STEP_TEXT, "file", "catalog file", FIELD_FILE, NULL, 0}, {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0},
    {STEP_TEXT, "object", "catalog object", FIELD_NAME, NULL, 0}};
static const struct record_step catalog_cast_steps[] = {
    {STEP_CHOICE_LIST, "kind", "catalog cast kind", FIELD_KIND, catalog_cast_kinds, 2},
    {STEP_TEXT, "file", "catalog cast file", FIELD_FILE, NULL, 0}, {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0},
    {STEP_TEXT, "type", "catalog cast type", FIELD_TARGET, NULL, 0}};

static const struct record_step use_steps[] = {
    {STEP_CHOICE_LIST, "kind", "contract use kind", FIELD_KIND, use_kinds, 17}, {STEP_TEXT, "file", "contract use file", FIELD_FILE, NULL, 0},
    {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0}, {STEP_TEXT, "name", "contract use name", FIELD_NAME, NULL, 0}};

static const struct record_step link_steps[] = {
    {STEP_CHOICE_LIST, "kind", "linked kind", FIELD_KIND, link_kinds, 6}, {STEP_FLAG, "defined", "linked defined must be true or false", FIELD_NONE, NULL, 0},
    {STEP_TEXT, "file", "linked file", FIELD_FILE, NULL, 0}, {STEP_LINE, "line", "line", FIELD_NONE, NULL, 0},
    {STEP_TEXT, "name", "linked name", FIELD_NAME, NULL, 0}, {STEP_MAYBE, "type", "linked type", FIELD_TARGET, NULL, 0}};

static const struct record_spec specs[] = {
    {"pointer_casts", "pointer cast", cast_keys, 5, pointer_steps, 5},
    {"int_casts", "integer cast", cast_keys, 5, int_steps, 5},
    {"unions", "union", union_keys, 3, union_steps, 3},
    {"side_effects", "side effect", effect_keys, 3, effect_steps, 3},
    {"names", "declared name", name_keys, 7, name_steps, 7},
    {"declared_types", "declared type", type_keys, 5, type_steps, 5},
    {"plain_chars", "plain char", char_keys, 3, char_steps, 3},
    {"catalogs", "catalog definition", catalog_keys, 3, catalog_steps, 3},
    {"catalog_casts", "catalog cast", catalog_cast_keys, 4, catalog_cast_steps, 4},
    {"contract_uses", "contract use", use_keys, 4, use_steps, 4},
    {"linked", "linked declaration", link_keys, 6, link_steps, 6},
};

static struct text *field_of(struct structure_fact *fact, enum field field)
{
    struct text *fields[] = {NULL, &fact->file, &fact->kind, &fact->name, &fact->from, &fact->target, &fact->scope, &fact->linkage};
    return fields[field];
}

static bool choice_fails(const struct facts_reader *reader, const struct record_step *step, const struct json_value *value)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, step->what);
    if (step->kind == STEP_CHOICE_REPR) {
        pyrepr_value(&message, value);
        return facts_fail_text(reader, buffer_text(&message));
    }
    buffer_add_string(&message, " must be one of ");
    for (size_t i = 0; i < step->choice_count; i++) {
        buffer_add_string(&message, i > 0 ? ", " : "");
        buffer_add_string(&message, step->choices[i]);
    }
    return facts_fail_text(reader, buffer_text(&message));
}

static bool run_choice(const struct facts_reader *reader, const struct record_step *step, const struct json_value *value,
                       struct structure_fact *fact)
{
    struct name_list choices = {step->choices, step->choice_count};
    if (value->kind != JSON_STRING || !pycheck_name_in(value->string, choices)) {
        return choice_fails(reader, step, value);
    }
    *field_of(fact, step->field) = value->string;
    return true;
}

static bool run_string(const struct facts_reader *reader, const struct record_step *step, struct json_value *value,
                       struct structure_fact *fact)
{
    bool string = value->kind == JSON_STRING;
    *field_of(fact, step->field) = string ? value->string : text_of("");
    if (step->kind == STEP_MAYBE) {
        return string || value->kind == JSON_NULL || facts_fail_with(reader, step->what, " must be a string or null");
    }
    return string || facts_fail_with(reader, step->what, " must be a string");
}

static bool run_step(const struct facts_reader *reader, const struct record_step *step, struct json_value *value,
                     struct structure_fact *fact)
{
    switch (step->kind) {
    case STEP_CHOICE_REPR:
    case STEP_CHOICE_LIST:
        return run_choice(reader, step, value, fact);
    case STEP_FLAG:
        fact->flag = value->kind == JSON_TRUE;
        return value->kind == JSON_TRUE || value->kind == JSON_FALSE || facts_fail(reader, step->what);
    case STEP_TEXT:
        return structure_text(reader, value, step->what, field_of(fact, step->field));
    case STEP_STRING:
    case STEP_MAYBE:
        return run_string(reader, step, value, fact);
    case STEP_LINE:
        return facts_natural(reader, value, step->what, &fact->line);
    }
    return false;
}

static bool parse_record(const struct facts_reader *reader, const struct record_spec *spec, const struct json_value *entry,
                         struct structure_fact *fact)
{
    struct name_list keys = {spec->keys, spec->key_count};
    if (!structure_exact(reader, entry, keys, spec->what)) {
        return false;
    }
    for (size_t i = 0; i < spec->step_count; i++) {
        if (!run_step(reader, &spec->steps[i], json_get_literal(entry, spec->steps[i].key), fact)) {
            return false;
        }
    }
    return true;
}

static const struct record_spec *spec_of(const char *list)
{
    for (size_t i = 0; i < sizeof specs / sizeof specs[0]; i++) {
        if (text_is(text_of(list), specs[i].list)) {
            return &specs[i];
        }
    }
    return NULL;
}

bool structure_records(const struct facts_reader *reader, const struct json_value *value, const char *kind, struct structure_facts *facts)
{
    const struct record_spec *spec = spec_of(kind);
    facts->items = NULL;
    facts->count = 0;
    if (value == NULL || value->kind == JSON_NULL) {
        return true;
    }
    if (!structure_list(reader, value, spec->list)) {
        return false;
    }
    facts->items = arena_allocate(reader->arena, (value->count + 1) * sizeof *facts->items);
    for (size_t i = 0; i < value->count; i++) {
        struct structure_fact empty = {{"", 0}, NULL, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, {"", 0}, false};
        facts->items[i] = empty;
        if (!parse_record(reader, spec, value->items[i], &facts->items[i])) {
            return false;
        }
        facts->count++;
    }
    return true;
}
