#include "linked_types.h"

#include "buffer.h"
#include "pytext.h"

#include <string.h>

static const char *const plain_type_words[] = {"void", "char", "short", "int", "long", "float", "double", "signed", "unsigned",
                                               "_Bool", "bool", "_Complex", "__int128", "_Float16", "__fp16", "__bf16", "_Float128",
                                               "__float128", "__ibm128"};

struct type_reader {
    struct linked_types *types;
    const struct text *tokens;
    size_t next;
    size_t end;
    bool unread;
};

struct specifiers {
    struct list words;
    const struct ctype *typed;
    unsigned qualifiers;
};

static const struct ctype *read_suffixes(struct type_reader *reader, const struct ctype *type);
static const struct ctype *read_declarator(struct type_reader *reader, const struct ctype *type);
static const struct ctype *linked_type_tokens(struct type_reader *reader);

static struct text peek(const struct type_reader *reader, size_t ahead)
{
    size_t place = reader->next + ahead;
    return place < reader->end ? reader->tokens[place] : text_of("");
}

static bool at_token(const struct type_reader *reader, const char *literal)
{
    return text_is(peek(reader, 0), literal);
}

static const struct ctype *refused(struct type_reader *reader)
{
    reader->unread = true;
    reader->next = reader->end;
    return NULL;
}

static size_t closing(const struct type_reader *reader, size_t open)
{
    long depth = 0;
    for (size_t place = open; place < reader->end; place++) {
        struct text token = reader->tokens[place];
        depth += text_is(token, "(") || text_is(token, "[") ? 1 : 0;
        depth -= text_is(token, ")") || text_is(token, "]") ? 1 : 0;
        if (depth == 0) {
            return place;
        }
    }
    return reader->end;
}

static struct type_reader part_of(const struct type_reader *reader, size_t start, size_t end)
{
    struct type_reader part = {reader->types, reader->tokens, start, end, false};
    return part;
}

static unsigned qualifier_of(struct text token)
{
    if (text_is(token, "const")) {
        return QUALIFIER_CONST;
    }
    if (text_is(token, "volatile") || text_is(token, "__volatile__")) {
        return QUALIFIER_VOLATILE;
    }
    if (text_is(token, "restrict") || text_is(token, "__restrict") || text_is(token, "__restrict__")) {
        return QUALIFIER_RESTRICT;
    }
    return text_is(token, "_Atomic") ? QUALIFIER_ATOMIC : 0;
}

static bool in_words(struct text token, const char *const *words, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (text_is(token, words[i])) {
            return true;
        }
    }
    return false;
}

static bool is_identifier(struct text token)
{
    char first = token.length > 0 ? token.bytes[0] : '0';
    return first == '_' || (first >= 'a' && first <= 'z') || (first >= 'A' && first <= 'Z');
}

static void add_word(struct type_reader *reader, struct specifiers *specifiers, struct text word)
{
    list_add_text(reader->types->arena, &specifiers->words, text_is(word, "bool") ? text_of("_Bool") : word);
}

static struct text joined_range(const struct type_reader *reader, size_t start, size_t end, const char *between)
{
    struct buffer out;
    buffer_start(&out, reader->types->arena);
    for (size_t place = start; place < end; place++) {
        buffer_add_string(&out, place > start ? between : "");
        buffer_add_text(&out, reader->tokens[place]);
    }
    return buffer_text(&out);
}

static bool read_atomic(struct type_reader *reader, struct specifiers *specifiers)
{
    size_t close = closing(reader, reader->next + 1);
    struct type_reader inner = part_of(reader, reader->next + 2, close);
    const struct ctype *type = close < reader->end ? linked_type_tokens(&inner) : NULL;
    if (type == NULL || specifiers->typed != NULL) {
        return refused(reader) != NULL;
    }
    specifiers->typed = ctype_qualified(reader->types->arena, type, QUALIFIER_ATOMIC);
    reader->next = close + 1;
    return true;
}

static bool read_grouped_word(struct type_reader *reader, struct specifiers *specifiers)
{
    size_t close = closing(reader, reader->next + 1);
    if (close >= reader->end) {
        return refused(reader) != NULL;
    }
    add_word(reader, specifiers, joined_range(reader, reader->next, close + 1, ""));
    reader->next = close + 1;
    return true;
}

static bool read_tag(struct type_reader *reader, struct specifiers *specifiers)
{
    struct text name = peek(reader, 1);
    if (name.length == 0 || text_is(name, "*") || text_is(name, "(") || text_is(name, "[")) {
        return refused(reader) != NULL;
    }
    add_word(reader, specifiers, joined_range(reader, reader->next, reader->next + 2, " "));
    reader->next += 2;
    return true;
}

static bool read_typedef(struct type_reader *reader, struct specifiers *specifiers)
{
    const struct ctype *type = linked_typedef(reader->types, peek(reader, 0));
    if (type == NULL) {
        return refused(reader) != NULL;
    }
    specifiers->typed = type;
    reader->next++;
    return true;
}

static bool read_qualifier(struct type_reader *reader, struct specifiers *specifiers, unsigned qualifier)
{
    if (qualifier == QUALIFIER_ATOMIC && text_is(peek(reader, 1), "(")) {
        return read_atomic(reader, specifiers);
    }
    specifiers->qualifiers |= qualifier;
    reader->next++;
    return true;
}

static bool is_tag_word(struct text token)
{
    return text_is(token, "struct") || text_is(token, "union") || text_is(token, "enum");
}

static bool is_grouped_word(const struct type_reader *reader, struct text token)
{
    bool grouped = text_is(peek(reader, 1), "(");
    return (text_is(token, "_BitInt") && grouped) || text_starts_with(token, text_of("__attribute__"));
}

static bool read_word(struct type_reader *reader, struct specifiers *specifiers, struct text token)
{
    if (in_words(token, plain_type_words, sizeof plain_type_words / sizeof plain_type_words[0])) {
        add_word(reader, specifiers, token);
        reader->next++;
        return true;
    }
    bool first = specifiers->typed == NULL && specifiers->words.count == 0;
    return first && is_identifier(token) && read_typedef(reader, specifiers);
}

static bool read_specifier(struct type_reader *reader, struct specifiers *specifiers)
{
    struct text token = peek(reader, 0);
    unsigned qualifier = qualifier_of(token);
    if (qualifier != 0) {
        return read_qualifier(reader, specifiers, qualifier);
    }
    if (is_tag_word(token)) {
        return read_tag(reader, specifiers);
    }
    if (is_grouped_word(reader, token)) {
        return read_grouped_word(reader, specifiers);
    }
    return read_word(reader, specifiers, token);
}

static const struct ctype *specified(struct type_reader *reader)
{
    struct specifiers specifiers = {{NULL, 0, 0}, NULL, 0};
    while (reader->next < reader->end && read_specifier(reader, &specifiers)) {
    }
    bool both = specifiers.typed != NULL && specifiers.words.count > 0;
    bool none = specifiers.typed == NULL && specifiers.words.count == 0;
    struct arena *arena = reader->types->arena;
    if (both || none || reader->unread) {
        return refused(reader);
    }
    if (specifiers.typed != NULL) {
        return ctype_qualified(arena, specifiers.typed, specifiers.qualifiers);
    }
    struct ctype *base = ctype_new(arena, CTYPE_BASE, NULL);
    base->name = ctype_base_name(arena, &specifiers.words);
    base->qualifiers = specifiers.qualifiers;
    return base;
}

static unsigned read_qualifiers(struct type_reader *reader)
{
    unsigned qualifiers = 0;
    for (unsigned found = qualifier_of(peek(reader, 0)); found != 0; found = qualifier_of(peek(reader, 0))) {
        if (found == QUALIFIER_ATOMIC && text_is(peek(reader, 1), "(")) {
            return qualifiers;
        }
        qualifiers |= found;
        reader->next++;
    }
    return qualifiers;
}

static bool is_digits(struct text token)
{
    bool digits = token.length > 0;
    for (size_t i = 0; digits && i < token.length; i++) {
        digits = token.bytes[i] >= '0' && token.bytes[i] <= '9';
    }
    return digits;
}

static struct text array_size(const struct type_reader *reader, size_t start, size_t end)
{
    size_t first = start;
    while (first < end && (qualifier_of(reader->tokens[first]) != 0 || text_is(reader->tokens[first], "static"))) {
        first++;
    }
    if (first == end) {
        return text_of("");
    }
    return first + 1 == end && is_digits(reader->tokens[first]) ? reader->tokens[first] : text_of("?");
}

static const struct ctype *read_array(struct type_reader *reader, const struct ctype *type)
{
    size_t close = closing(reader, reader->next);
    if (close >= reader->end) {
        return refused(reader);
    }
    struct text size = array_size(reader, reader->next + 1, close);
    reader->next = close + 1;
    const struct ctype *element = read_suffixes(reader, type);
    if (element == NULL) {
        return NULL;
    }
    struct ctype *array = ctype_new(reader->types->arena, CTYPE_ARRAY, element);
    array->name = size;
    return array;
}

static size_t parameter_end(const struct type_reader *reader, size_t start, size_t end)
{
    size_t place = start;
    while (place < end && !text_is(reader->tokens[place], ",")) {
        bool open = text_is(reader->tokens[place], "(") || text_is(reader->tokens[place], "[");
        place = open ? closing(reader, place) + 1 : place + 1;
    }
    return place < end ? place : end;
}

static bool add_parameter(struct type_reader *reader, struct ctype *function, struct list *parameters, struct type_reader *part)
{
    if (part->end == part->next + 1 && text_is(peek(part, 0), "...")) {
        function->variadic = true;
        return true;
    }
    const struct ctype *type = linked_type_tokens(part);
    if (type == NULL) {
        return false;
    }
    const struct ctype **slot = list_add(reader->types->arena, parameters, sizeof *slot);
    *slot = ctype_parameter(reader->types->arena, type);
    return true;
}

static bool is_void(const struct ctype *type)
{
    return type->kind == CTYPE_BASE && type->qualifiers == 0 && text_is(type->name, "void");
}

static bool read_parameters(struct type_reader *reader, struct ctype *function, size_t start, size_t end)
{
    struct list parameters = {NULL, 0, 0};
    function->unprototyped = start == end;
    for (size_t place = start; place < end;) {
        size_t stop = parameter_end(reader, place, end);
        struct type_reader part = part_of(reader, place, stop);
        if (!add_parameter(reader, function, &parameters, &part)) {
            return false;
        }
        place = stop + 1;
    }
    function->parameters = parameters.items;
    function->parameter_count = parameters.count;
    if (parameters.count == 1 && !function->variadic && is_void(function->parameters[0])) {
        function->parameter_count = 0;
    }
    return true;
}

static const struct ctype *read_function(struct type_reader *reader, const struct ctype *type)
{
    size_t open = reader->next;
    size_t close = closing(reader, open);
    struct ctype *function = ctype_new(reader->types->arena, CTYPE_FUNCTION, NULL);
    if (close >= reader->end || !read_parameters(reader, function, open + 1, close)) {
        return refused(reader);
    }
    reader->next = close + 1;
    size_t marks = reader->next;
    while (text_starts_with(peek(reader, 0), text_of("__attribute__"))) {
        reader->next++;
    }
    function->name = joined_range(reader, marks, reader->next, " ");
    const struct ctype *result = read_suffixes(reader, type);
    function->inner = result != NULL ? ctype_unqualified(reader->types->arena, result) : NULL;
    return result != NULL ? function : NULL;
}

static const struct ctype *read_suffixes(struct type_reader *reader, const struct ctype *type)
{
    if (at_token(reader, "[")) {
        return read_array(reader, type);
    }
    return at_token(reader, "(") ? read_function(reader, type) : type;
}

static const struct ctype *read_group(struct type_reader *reader, const struct ctype *type)
{
    size_t close = closing(reader, reader->next);
    if (close >= reader->end) {
        return refused(reader);
    }
    struct type_reader inner = part_of(reader, reader->next + 1, close);
    reader->next = close + 1;
    const struct ctype *outer = read_suffixes(reader, type);
    const struct ctype *whole = outer != NULL ? read_declarator(&inner, outer) : NULL;
    if (whole == NULL || inner.unread || inner.next != inner.end) {
        return refused(reader);
    }
    return whole;
}

static const struct ctype *read_declarator(struct type_reader *reader, const struct ctype *type)
{
    while (at_token(reader, "*")) {
        reader->next++;
        struct ctype *pointer = ctype_new(reader->types->arena, CTYPE_POINTER, type);
        pointer->qualifiers = read_qualifiers(reader);
        type = pointer;
    }
    bool grouped = at_token(reader, "(") && text_is(peek(reader, 1), "*");
    return grouped ? read_group(reader, type) : read_suffixes(reader, type);
}

static const struct ctype *linked_type_tokens(struct type_reader *reader)
{
    const struct ctype *base = specified(reader);
    const struct ctype *type = base != NULL ? read_declarator(reader, base) : NULL;
    return type == NULL || reader->unread || reader->next != reader->end ? NULL : type;
}

const struct ctype *linked_type_read(struct linked_types *types, struct text type)
{
    struct list tokens = linked_type_split(types->arena, type);
    struct type_reader reader = {types, tokens.items, 0, tokens.count, false};
    return linked_type_tokens(&reader);
}
