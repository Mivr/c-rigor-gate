#include "literals.h"

#include "latin1.h"
#include "pytext.h"

#include <string.h>

enum { LARGEST_DECIMAL_DIGITS = 4300, LAST_PRINTABLE = 0x7E };

struct integer_literal {
    bool hexadecimal;
    struct text digits;
    struct text suffix;
};

static size_t count_of(struct text value, const char *set)
{
    size_t count = 0;
    while (count < value.length && value.bytes[count] != '\0' && strchr(set, value.bytes[count]) != NULL) {
        count++;
    }
    return count;
}

static bool split_literal(struct text value, struct integer_literal *literal)
{
    bool prefixed = text_starts_with(value, text_of("0x")) || text_starts_with(value, text_of("0X"));
    literal->hexadecimal = prefixed && count_of(text_from(value, 2), "0123456789abcdefABCDEF") > 0;
    struct text rest = literal->hexadecimal ? text_from(value, 2) : value;
    size_t digits = count_of(rest, literal->hexadecimal ? "0123456789abcdefABCDEF" : "0123456789");
    if (!literal->hexadecimal && rest.length > 0 && rest.bytes[0] == '0') {
        digits = 1;
    }
    literal->digits = text_slice(rest, 0, digits);
    literal->suffix = text_from(rest, digits);
    return digits > 0 && count_of(literal->suffix, "uUlL") == literal->suffix.length;
}

static bool is_small(struct text digits, char value)
{
    return count_of(digits, "0") + 1 == digits.length && digits.bytes[digits.length - 1] == value;
}

static struct text increment(struct arena *arena, struct text digits, char last)
{
    char *next = arena_allocate(arena, digits.length + 1);
    next[0] = '0';
    for (size_t i = 0; i < digits.length; i++) {
        char digit = digits.bytes[i];
        next[i + 1] = (char)(digit >= 'A' && digit <= 'F' ? digit - 'A' + 'a' : digit);
    }
    size_t place = digits.length;
    while (next[place] == last) {
        next[place--] = '0';
    }
    next[place] = (char)(next[place] == '9' ? 'a' : next[place] + 1);
    struct text all = {next, digits.length + 1};
    return text_from(all, count_of(all, "0"));
}

static bool refuse_digits(struct work work, size_t count)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "Exceeds the limit (4300 digits) for integer string conversion: value has ");
    buffer_add_unsigned(&message, count);
    buffer_add_string(&message, " digits; use sys.set_int_max_str_digits() to increase the limit");
    return !work.failure->raised && work_fail(work, "ValueError", &message);
}

void literals_integer(struct generator *generator, const struct function_scope *function, struct span span)
{
    struct integer_literal literal;
    struct arena *arena = generator->work.arena;
    if (!split_literal(source_slice(&generator->source, span), &literal)) {
        return;
    }
    if (!literal.hexadecimal && literal.digits.length > LARGEST_DECIMAL_DIGITS) {
        refuse_digits(generator->work, literal.digits.length);
        return;
    }
    struct text next = text_of("0");
    if (literal.hexadecimal || !is_small(literal.digits, '1')) {
        next = increment(arena, literal.digits, literal.hexadecimal ? 'f' : '9');
    }
    next = text_concat(arena, literal.hexadecimal ? text_concat(arena, text_of("0x"), next) : next, literal.suffix);
    generator_add(generator, function, (struct change){MUTATION_INTEGER_LITERAL, span, next});
}

static bool is_plain(char byte)
{
    return byte != '"' && byte != '\\';
}

void literals_string(struct generator *generator, const struct function_scope *function, struct span span)
{
    struct text value = source_slice(&generator->source, span);
    if (value.length < 3 || value.bytes[0] != '"' || value.bytes[value.length - 1] != '"') {
        return;
    }
    generator_add(generator, function, (struct change){MUTATION_STRING_LITERAL, span, text_of("\"\"")});
    unsigned char first = (unsigned char)value.bytes[1];
    if (first >= LAST_PRINTABLE || !is_plain((char)first) || !is_plain((char)(first + 1))) {
        return;
    }
    char *next = arena_allocate(generator->work.arena, 1);
    *next = (char)(first + 1);
    struct span byte = {true, span.begin + 1, span.begin + 2};
    generator_add(generator, function, (struct change){MUTATION_STRING_LITERAL, byte, (struct text){next, 1}});
}

void literals_character(struct generator *generator, const struct function_scope *function, struct span span)
{
    struct arena *arena = generator->work.arena;
    struct text value = source_slice(&generator->source, span);
    if (!text_ends_with(value, text_of("'")) || !text_contains(text_slice(value, 0, value.length - 1), "'")) {
        return;
    }
    struct text opened = text_concat(arena, text_of("("), latin1_decode(arena, value));
    generator_add(generator, function, (struct change){MUTATION_CHAR_LITERAL, span, text_concat(arena, opened, text_of(" + 1)"))});
}

void literals_enumerator(struct generator *generator, const struct function_scope *function, const struct ast_node *node)
{
    const struct json_value *target = ast_object(generator->work, node->json, "referencedDecl");
    const struct json_value *next = json_get(generator->declared.successors, ast_text(generator->work, target, "id"));
    bool enumerator = json_is_string(ast_member(target, "kind"), "EnumConstantDecl");
    if (!enumerator || next == NULL || next->string.length == 0) {
        return;
    }
    if (source_identifier(&generator->source, node->span.begin).length > 0) {
        generator_add(generator, function, (struct change){MUTATION_ENUM_CONSTANT, node->span, next->string});
    }
}

static struct text decrement(struct arena *arena, struct text digits, char last)
{
    char *next = arena_allocate(arena, digits.length);
    for (size_t i = 0; i < digits.length; i++) {
        char digit = digits.bytes[i];
        next[i] = (char)(digit >= 'A' && digit <= 'F' ? digit - 'A' + 'a' : digit);
    }
    size_t place = digits.length - 1;
    while (next[place] == '0') {
        next[place--] = last;
    }
    next[place] = (char)(next[place] == 'a' ? '9' : next[place] - 1);
    struct text all = {next, digits.length};
    size_t zeros = count_of(all, "0");
    return text_from(all, zeros == all.length ? zeros - 1 : zeros);
}

static void add_named(struct generator *generator, const struct function_scope *function, struct span span, const struct text *parts)
{
    struct arena *arena = generator->work.arena;
    struct text written = text_concat(arena, text_concat(arena, parts[0], parts[1]), parts[2]);
    generator_add(generator, function, (struct change){MUTATION_NAMED_CONSTANT, span, written});
}

static void note_header_read(struct generator *generator, const struct function_scope *function, const struct json_value *place)
{
    struct arena *arena = generator->work.arena;
    if (place == NULL) {
        return;
    }
    struct text name = place->items[3]->string;
    struct text key = text_concat(arena, text_concat(arena, place->items[2]->string, text_of("\n")), name);
    if (json_get(generator->header_seen, key) != NULL) {
        return;
    }
    json_put(arena, generator->header_seen, key, json_new(arena, JSON_TRUE));
    struct header_read *read = list_add(arena, &generator->header_reads, sizeof *read);
    *read = (struct header_read){place->items[2]->string, (size_t)place->items[0]->integer, (size_t)place->items[1]->integer, name, function->name,
                                 place->items[4]};
}

void literals_named_constant(struct generator *generator, const struct function_scope *function, const struct ast_node *node)
{
    const struct json_value *target = ast_object(generator->work, node->json, "referencedDecl");
    struct text declaration = ast_text(generator->work, target, "id");
    const struct json_value *place = json_get(generator->declared.constants, declaration);
    struct integer_literal literal;
    note_header_read(generator, function, json_get(generator->declared.header_constants, declaration));
    if (place == NULL || place->count != 2) {
        return;
    }
    struct span span = {true, (size_t)place->items[0]->integer, (size_t)place->items[1]->integer};
    if (!split_literal(source_slice(&generator->source, span), &literal) || literal.digits.length > LARGEST_DECIMAL_DIGITS) {
        return;
    }
    char last = literal.hexadecimal ? 'f' : '9';
    struct text prefix = text_of(literal.hexadecimal ? "0x" : "");
    const struct text raised[] = {prefix, increment(generator->work.arena, literal.digits, last), literal.suffix};
    add_named(generator, function, span, raised);
    if (count_of(literal.digits, "0") < literal.digits.length) {
        const struct text lowered[] = {prefix, decrement(generator->work.arena, literal.digits, last), literal.suffix};
        add_named(generator, function, span, lowered);
    }
}
