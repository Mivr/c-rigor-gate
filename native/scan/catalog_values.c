#include "catalog.h"

#include <stdint.h>
#include <string.h>

enum { QUOTE_ESCAPE = 92, U16_LIMIT = 65535, NAME_LIMIT = 47 };



struct member_spec {
    const char *name;
    unsigned long long low_magnitude;
    unsigned long long high;
    const char *const *words;
};

static const char *const scalar_words[] = {"", "EV_U8", "EV_U16", "EV_U32", "EV_U64", "EV_I8", "EV_I16", "EV_I32", "EV_I64", "EV_CHAR", NULL};
static const char *const role_words[] = {"EV_PLAIN", "EV_RESERVED", "EV_TAIL_PART", "EV_TAIL_COUNT", NULL};
static const char *const border_words[] = {"", "EV_INTERNAL", "EV_EXTERNAL", NULL};
static const char *const use_words[] = {"", "EV_CONSUMED", "EV_RECORDED_ONLY", NULL};
static const char *const tail_words[] = {"EV_TAIL_NONE", "EV_TAIL_TEXT", "EV_TAIL_RECORDS", NULL};

static const struct member_spec field_specs[] = {
    {"name", 0, 0, NULL},
    {"scalar", 0, 0, scalar_words},
    {"role", 0, 0, role_words},
    {"offset", 0, 4294967295ULL, NULL},
    {"count", 0, 4294967295ULL, NULL},
    {"bounded", 0, 1, NULL},
    {"low", (unsigned long long)INT64_MAX + 1, INT64_MAX, NULL},
    {"high", (unsigned long long)INT64_MAX + 1, INT64_MAX, NULL},
    {NULL, 0, 0, NULL},
};

static const struct member_spec entry_specs[] = {
    {"name", 0, 0, NULL},
    {"border", 0, 0, border_words},
    {"use", 0, 0, use_words},
    {"fixed_bytes", 0, 4294967295ULL, NULL},
    {"fields", 0, 0, NULL},
    {"field_count", 0, U16_LIMIT, NULL},
    {"tail", 0, 0, tail_words},
    {"tail_max_bytes", 0, 4294967295ULL, NULL},
    {"tail_record_bytes", 0, 4294967295ULL, NULL},
    {"tail_fields", 0, 0, NULL},
    {"tail_field_count", 0, U16_LIMIT, NULL},
    {NULL, 0, 0, NULL},
};

static const struct member_spec book_specs[] = {
    {"name", 0, 0, NULL},
    {"scope", 0, U16_LIMIT, NULL},
    {"entries", 0, 0, NULL},
    {"entry_count", 0, U16_LIMIT, NULL},
    {"libraries", 0, 0, NULL},
    {"library_count", 0, U16_LIMIT, NULL},
    {NULL, 0, 0, NULL},
};

static const char *const kind_words[OBJECT_KINDS] = {"ev_field", "ev_entry", "ev_entry", "ev_catalog", "ev_catalog"};

static const struct member_spec *specs_of(const struct catalog_object *object)
{
    return object->kind == OBJECT_FIELDS ? field_specs : object->kind == OBJECT_ENTRY ? entry_specs : book_specs;
}

const char *catalog_type_word(enum catalog_object_kind kind)
{
    return kind < OBJECT_KINDS ? kind_words[kind] : "";
}

const char *catalog_member_name(const struct catalog_object *object, size_t member)
{
    return specs_of(object)[member].name;
}

static const struct catalog_source *source_of(const struct catalog_reader *reader)
{
    return &reader->scan->units[reader->object->unit].source;
}

static bool refuse(struct catalog_reader *reader, const char *rule, size_t member)
{
    struct text spelled = reader->given[member] ? catalog_span_text(reader->scan->work.arena, source_of(reader), reader->spans[member]) : text_of("");
    catalog_finding(reader->scan, rule, text_of(catalog_member_name(reader->object, member)), spelled);
    return false;
}

static size_t member_named(const struct member_spec *specs, struct text name)
{
    size_t member = 0;
    while (specs[member].name != NULL && !text_is(name, specs[member].name)) {
        member++;
    }
    return member;
}

static bool designated(struct catalog_reader *reader, struct catalog_span part)
{
    const struct catalog_source *source = source_of(reader);
    const struct member_spec *specs = specs_of(reader->object);
    bool shaped = catalog_token_is(source, part.start, ".") && catalog_token_kind_is(source, part.start + 1, CATALOG_NAME) &&
                  catalog_token_is(source, part.start + 2, "=") && part.end > part.start + 3;
    size_t member = shaped ? member_named(specs, source->tokens[part.start + 1].text) : 0;
    if (!shaped || specs[member].name == NULL || reader->given[member]) {
        catalog_finding(reader->scan, "initializer-form", text_of(""), catalog_span_text(reader->scan->work.arena, source, part));
        return false;
    }
    reader->given[member] = true;
    reader->spans[member] = (struct catalog_span){part.start + 3, part.end};
    return true;
}

static bool positional(struct catalog_reader *reader, struct catalog_span part, size_t member)
{
    const struct catalog_source *source = source_of(reader);
    if (specs_of(reader->object)[member].name == NULL || part.end == part.start || catalog_token_is(source, part.start, ".")) {
        catalog_finding(reader->scan, "initializer-form", text_of(""), catalog_span_text(reader->scan->work.arena, source, part));
        return false;
    }
    reader->given[member] = true;
    reader->spans[member] = part;
    return true;
}

bool catalog_reader_open(struct catalog_reader *reader, struct catalog_span body)
{
    const struct catalog_source *source = source_of(reader);
    struct list parts = {NULL, 0, 0};
    memset(reader->given, 0, sizeof reader->given);
    catalog_split_list(reader->scan->work.arena, source, body, &parts);
    const struct catalog_span *spans = parts.items;
    bool by_name = parts.count > 0 && catalog_token_is(source, spans[0].start, ".");
    bool read = true;
    for (size_t i = 0; read && i < parts.count; i++) {
        read = by_name ? designated(reader, spans[i]) : positional(reader, spans[i], i);
    }
    return read;
}

bool catalog_read_number(struct catalog_reader *reader, size_t member, struct catalog_number *number)
{
    const struct member_spec *spec = &specs_of(reader->object)[member];
    *number = (struct catalog_number){false, 0};
    if (!reader->given[member]) {
        return true;
    }
    if (!catalog_evaluate((struct catalog_place){reader->scan, reader->object->unit, reader->spans[member]}, number)) {
        return refuse(reader, "value-form", member);
    }
    if (!catalog_number_fits(*number, spec->low_magnitude, spec->high)) {
        return refuse(reader, "value-range", member);
    }
    catalog_check_value(reader, member, *number);
    return true;
}

bool catalog_read_unsigned(struct catalog_reader *reader, size_t member, unsigned long long *value)
{
    struct catalog_number number;
    bool read = catalog_read_number(reader, member, &number);
    *value = read ? number.magnitude : 0;
    return read;
}

bool catalog_read_word(struct catalog_reader *reader, size_t member, unsigned *value)
{
    const struct member_spec *spec = &specs_of(reader->object)[member];
    struct catalog_span span = reader->spans[member];
    *value = 0;
    if (!reader->given[member]) {
        return true;
    }
    const struct catalog_source *source = source_of(reader);
    for (unsigned word = 0; span.end == span.start + 1 && spec->words[word] != NULL; word++) {
        if (spec->words[word][0] != '\0' && catalog_token_is(source, span.start, spec->words[word])) {
            *value = word;
            catalog_check_value(reader, member, (struct catalog_number){false, word});
            return true;
        }
    }
    return refuse(reader, "value-form", member);
}

bool catalog_read_string(struct catalog_reader *reader, size_t member, struct text *value)
{
    const struct catalog_source *source = source_of(reader);
    struct catalog_span span = reader->spans[member];
    bool literal = reader->given[member] && span.end == span.start + 1 && catalog_token_kind_is(source, span.start, CATALOG_STRING);
    struct text quoted = literal ? source->tokens[span.start].text : text_of("\"\"");
    *value = (struct text){quoted.bytes + 1, quoted.length - 2};
    if (!literal || memchr(value->bytes, QUOTE_ESCAPE, value->length) != NULL || value->length > NAME_LIMIT) {
        return refuse(reader, "value-form", member);
    }
    return true;
}

bool catalog_value_is_null(const struct catalog_source *source, struct catalog_span span)
{
    static const char *const words[] = {"(", "(", "void", "*", ")", "0", ")"};
    bool null = span.end == span.start + sizeof words / sizeof words[0];
    for (size_t i = 0; null && i < sizeof words / sizeof words[0]; i++) {
        null = catalog_token_is(source, span.start + i, words[i]);
    }
    return null;
}

bool catalog_read_pointer(struct catalog_reader *reader, size_t member, enum catalog_object_kind kind, const struct catalog_object **found)
{
    *found = NULL;
    if (!reader->given[member] || catalog_value_is_null(source_of(reader), reader->spans[member])) {
        return true;
    }
    return catalog_reference((struct catalog_place){reader->scan, reader->object->unit, reader->spans[member]}, kind, found);
}

static bool is_count_idiom(const struct catalog_source *source, struct catalog_span span, struct text array)
{
    static const char *const words[] = {"sizeof", "", "/", "sizeof", "", "[", "0", "]"};
    bool idiom = span.end == span.start + sizeof words / sizeof words[0];
    for (size_t i = 0; idiom && i < sizeof words / sizeof words[0]; i++) {
        struct text token = source->tokens[span.start + i].text;
        idiom = words[i][0] == '\0' ? text_equal(token, array) : text_is(token, words[i]);
    }
    return idiom;
}

bool catalog_read_count(struct catalog_reader *reader, size_t member, const struct catalog_object *array, size_t length)
{
    struct catalog_number number = {false, 0};
    bool idiom = array != NULL && reader->given[member] && is_count_idiom(source_of(reader), reader->spans[member], array->name);
    if (idiom) {
        number.magnitude = length;
        catalog_check_value(reader, member, number);
    } else if (!catalog_read_number(reader, member, &number)) {
        return false;
    }
    if (number.negative || number.magnitude != length) {
        return refuse(reader, "count-mismatch", member);
    }
    return true;
}
