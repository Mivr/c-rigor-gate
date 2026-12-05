#include "facts.h"

#include "buffer.h"
#include "pycheck.h"

struct site_shape {
    const char *list_message;
    const char *what;
    const char *key;
    bool file_first;
    bool gate;
};

static const struct site_shape pragma_shape = {"pragmas must be a list", "pragma", "text", true, false};
static const struct site_shape attribute_shape = {"attribute must be a list", "attribute", "name", false, false};
static const struct site_shape identifier_shape = {"identifier must be a list", "identifier", "name", false, true};
static const struct site_shape directive_shape = {"line directive must be a list", "line directive", "name", false, false};
static const struct site_shape guard_shape = {"guards must be a list", "guard", "function", true, false};
static const struct site_shape include_shape = {"system_includes must be a list", "system include", "name", false, false};
static const struct site_shape call_shape = {"libc call must be a list", "libc call", "name", false, false};
static const struct site_shape stored_shape = {"stored declaration must be a list", "stored declaration", "name", false, false};
static const struct site_shape escape_shape = {"escape must be a list", "escape", "name", false, false};

static const char *const unit_keys[] = {"name", "defined", "weak", "undefined", "pragmas", "attributes", "identifiers",
                                        "line_directives"};
static const char *const optional_keys[] = {"mutable", "data", "guards", "system_includes", "libc_calls", "stored", "escapes"};
static const char *const data_keys[] = {"name", "size", "section", "local"};
static const char *const sections[] = {"ro", "data", "bss", "tls"};

static bool exact(const struct facts_reader *reader, const struct json_value *object, struct name_list keys, const char *what)
{
    if (pycheck_exact_keys(object, keys)) {
        return true;
    }
    struct buffer why;
    buffer_start(&why, reader->arena);
    buffer_add_string(&why, what);
    buffer_add_string(&why, " must be an object with exactly the keys ");
    pycheck_sorted_names(&why, keys);
    return facts_fail_text(reader, buffer_text(&why));
}

static bool text_field(const struct facts_reader *reader, const struct json_value *value, const char *what, struct text *out)
{
    if (value->kind != JSON_STRING) {
        return facts_fail_with(reader, what, " must be a string");
    }
    *out = value->string;
    return true;
}

static bool site_fields(const struct facts_reader *reader, const struct site_shape *shape, const struct json_value *entry,
                        struct fact_site *site)
{
    const char *what = shape->what;
    struct json_value *key = json_get_literal(entry, shape->key);
    struct json_value *file = json_get_literal(entry, "file");
    struct json_value *line = json_get_literal(entry, "line");
    if (shape->file_first) {
        return text_field(reader, file, what, &site->file) && facts_natural(reader, line, what, &site->line) &&
               text_field(reader, key, what, &site->name);
    }
    return text_field(reader, key, what, &site->name) && text_field(reader, file, what, &site->file) &&
           facts_natural(reader, line, what, &site->line);
}

struct site_reader {
    const struct facts_reader *reader;
    const struct site_shape *shape;
};

static bool gate_flag(const struct facts_reader *reader, const struct json_value *flag, bool *gate)
{
    if (flag != NULL && flag->kind != JSON_TRUE && flag->kind != JSON_FALSE) {
        return facts_fail(reader, "identifier gate must be a boolean");
    }
    *gate = flag != NULL && flag->kind == JSON_TRUE;
    return true;
}

static bool parse_site(struct site_reader parse, const struct json_value *entry, struct fact_site *site, bool *gate)
{
    const struct site_shape *shape = parse.shape;
    bool has_gate = shape->gate && entry->kind == JSON_OBJECT && json_get_literal(entry, "gate") != NULL;
    const char *names[] = {shape->key, "file", "line", "gate"};
    struct name_list keys = {names, has_gate ? 4 : 3};
    if (!exact(parse.reader, entry, keys, shape->what) || !site_fields(parse.reader, shape, entry, site)) {
        return false;
    }
    return gate_flag(parse.reader, has_gate ? json_get_literal(entry, "gate") : NULL, gate);
}

static bool parse_sites(struct site_reader parse, const struct json_value *entries, struct fact_sites *sites,
                        struct fact_sites *gate_sites)
{
    const struct facts_reader *reader = parse.reader;
    const struct site_shape *shape = parse.shape;
    if (entries->kind != JSON_ARRAY) {
        return facts_fail(reader, shape->list_message);
    }
    sites->items = arena_allocate(reader->arena, (entries->count + 1) * sizeof *sites->items);
    sites->count = 0;
    gate_sites->items = arena_allocate(reader->arena, (entries->count + 1) * sizeof *gate_sites->items);
    gate_sites->count = 0;
    for (size_t i = 0; i < entries->count; i++) {
        bool gate = false;
        struct fact_site *site = &sites->items[sites->count++];
        if (!parse_site(parse, entries->items[i], site, &gate)) {
            return false;
        }
        if (gate) {
            gate_sites->items[gate_sites->count++] = *site;
        }
    }
    return true;
}

static bool sites_of(struct site_reader parse, const struct json_value *unit, const char *key, struct fact_sites *sites)
{
    struct fact_sites ignored;
    const struct json_value *entries = json_get_literal(unit, key);
    if (entries == NULL) {
        sites->items = NULL;
        sites->count = 0;
        return true;
    }
    return parse_sites(parse, entries, sites, &ignored);
}

static bool names_match(const struct fact_sites *sites, const struct regex *pattern)
{
    for (size_t i = 0; i < sites->count; i++) {
        if (!regex_fullmatch(pattern, sites->items[i].name)) {
            return false;
        }
    }
    return true;
}

static bool data_fields(const struct facts_reader *reader, const struct json_value *entry, struct data_object *object)
{
    const struct json_value *name = json_get_literal(entry, "name");
    const struct json_value *section = json_get_literal(entry, "section");
    const struct json_value *local = json_get_literal(entry, "local");
    if (name->kind != JSON_STRING || !regex_fullmatch(&reader->patterns.symbol, name->string)) {
        return facts_fail(reader, "data object name must be a valid name");
    }
    if (section->kind != JSON_STRING || !pycheck_name_in(section->string, (struct name_list){sections, 4})) {
        return facts_fail(reader, "data object section must be one of ('ro', 'data', 'bss', 'tls')");
    }
    if (local->kind != JSON_TRUE && local->kind != JSON_FALSE) {
        return facts_fail(reader, "data object local must be a boolean");
    }
    object->name = name->string;
    object->section = section->string;
    object->local = local->kind == JSON_TRUE;
    return facts_natural(reader, json_get_literal(entry, "size"), "data object size", &object->size);
}

static bool data_entry(const struct facts_reader *reader, const struct json_value *entry, struct data_object *object)
{
    struct name_list keys = {data_keys, 4};
    return exact(reader, entry, keys, "data object") && data_fields(reader, entry, object);
}

static bool data_of(const struct facts_reader *reader, const struct json_value *unit, struct facts_unit *parsed)
{
    const struct json_value *entries = json_get_literal(unit, "data");
    parsed->data = NULL;
    parsed->data_count = 0;
    if (entries == NULL) {
        return true;
    }
    if (entries->kind != JSON_ARRAY) {
        return facts_fail(reader, "data must be a list");
    }
    parsed->data = arena_allocate(reader->arena, (entries->count + 1) * sizeof *parsed->data);
    for (size_t i = 0; i < entries->count; i++) {
        if (!data_entry(reader, entries->items[i], &parsed->data[parsed->data_count++])) {
            return false;
        }
    }
    return true;
}

static bool unit_shape(const struct facts_reader *reader, const struct json_value *unit)
{
    const char *names[15];
    size_t count = 0;
    for (size_t i = 0; i < 8; i++) {
        names[count++] = unit_keys[i];
    }
    for (size_t i = 0; i < 7 && unit->kind == JSON_OBJECT; i++) {
        if (json_get_literal(unit, optional_keys[i]) != NULL) {
            names[count++] = optional_keys[i];
        }
    }
    struct name_list keys = {names, count};
    return exact(reader, unit, keys, "unit");
}

static bool symbol_sets(const struct facts_reader *reader, const struct json_value *unit, struct facts_unit *parsed)
{
    const struct json_value *mutable_list = json_get_literal(unit, "mutable");
    parsed->mutable_symbols.items = NULL;
    parsed->mutable_symbols.count = 0;
    if (!facts_strings(reader, json_get_literal(unit, "defined"), "defined", &parsed->defined) ||
        !facts_strings(reader, json_get_literal(unit, "weak"), "weak", &parsed->weak)) {
        return false;
    }
    if (!text_set_is_subset(&parsed->weak, &parsed->defined)) {
        return facts_fail(reader, "weak symbols must be defined symbols");
    }
    if (mutable_list != NULL && !facts_strings(reader, mutable_list, "mutable", &parsed->mutable_symbols)) {
        return false;
    }
    if (!text_set_is_subset(&parsed->mutable_symbols, &parsed->defined)) {
        return facts_fail(reader, "mutable symbols must be defined symbols");
    }
    return true;
}

static bool head_fields(const struct facts_reader *reader, const struct json_value *unit, struct facts_unit *parsed)
{
    return unit_shape(reader, unit) && symbol_sets(reader, unit, parsed) && data_of(reader, unit, parsed) &&
           parse_sites((struct site_reader){reader, &identifier_shape}, json_get_literal(unit, "identifiers"),
                       &parsed->identifiers, &parsed->gate_identifiers) &&
           text_field(reader, json_get_literal(unit, "name"), "unit name", &parsed->name) &&
           facts_strings(reader, json_get_literal(unit, "undefined"), "undefined", &parsed->undefined);
}

static bool named_sites(const struct facts_reader *reader, struct fact_sites *sites, const struct regex *pattern, const char *why)
{
    return names_match(sites, pattern) || facts_fail(reader, why);
}

static bool site_lists(const struct facts_reader *reader, const struct json_value *unit, struct facts_unit *parsed)
{
    return sites_of((struct site_reader){reader, &pragma_shape}, unit, "pragmas", &parsed->pragmas) &&
           sites_of((struct site_reader){reader, &attribute_shape}, unit, "attributes", &parsed->attributes) &&
           sites_of((struct site_reader){reader, &directive_shape}, unit, "line_directives", &parsed->line_directives) &&
           sites_of((struct site_reader){reader, &guard_shape}, unit, "guards", &parsed->guards) &&
           sites_of((struct site_reader){reader, &include_shape}, unit, "system_includes", &parsed->system_includes) &&
           sites_of((struct site_reader){reader, &call_shape}, unit, "libc_calls", &parsed->libc_calls);
}

bool facts_parse_unit(const struct facts_reader *reader, const struct json_value *unit, struct facts_unit *parsed)
{
    const struct facts_patterns *patterns = &reader->patterns;
    return head_fields(reader, unit, parsed) && site_lists(reader, unit, parsed) &&
           sites_of((struct site_reader){reader, &stored_shape}, unit, "stored", &parsed->stored) &&
           named_sites(reader, &parsed->stored, &patterns->stored,
                       "stored declaration names must be `member|object|typedef <identifier>`") &&
           sites_of((struct site_reader){reader, &escape_shape}, unit, "escapes", &parsed->escapes) &&
           named_sites(reader, &parsed->escapes, &patterns->escape,
                       "escape names must be `return`, `store` or `call <identifier>`");
}
