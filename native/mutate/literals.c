#include "literals.h"

#include "latin1.h"
#include "literal_steps.h"
#include "pytext.h"

#include <string.h>

enum { LARGEST_DECIMAL_DIGITS = 4300, LAST_PRINTABLE = 0x7E };

static bool is_small(struct text digits, char value)
{
    return literal_count_of(digits, "0") + 1 == digits.length && digits.bytes[digits.length - 1] == value;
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
    if (!literal_split(source_slice(&generator->source, span), &literal)) {
        return;
    }
    if (!literal.hexadecimal && literal.digits.length > LARGEST_DECIMAL_DIGITS) {
        refuse_digits(generator->work, literal.digits.length);
        return;
    }
    struct text next = text_of("0");
    if (literal.hexadecimal || !is_small(literal.digits, '1')) {
        next = literal_increment(arena, literal.digits, literal.hexadecimal ? 'f' : '9');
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
    struct named_steps steps;
    note_header_read(generator, function, json_get(generator->declared.header_constants, declaration));
    if (place == NULL || place->count != 2) {
        return;
    }
    struct span span = {true, (size_t)place->items[0]->integer, (size_t)place->items[1]->integer};
    if (!literal_named_steps(generator->work.arena, source_slice(&generator->source, span), &steps)) {
        return;
    }
    generator_add(generator, function, (struct change){MUTATION_NAMED_CONSTANT, span, steps.raised});
    if (steps.lowers) {
        generator_add(generator, function, (struct change){MUTATION_NAMED_CONSTANT, span, steps.lowered});
    }
}
