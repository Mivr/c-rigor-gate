#include "linked_types.h"

#include "buffer.h"
#include "pytext.h"

#include <stdlib.h>
#include <string.h>

enum { WORD_SIGNED_AT, WORD_UNSIGNED_AT, WORD_SHORT_AT, WORD_LONG_AT, WORD_INT_AT, WORD_CHAR_AT, INTEGER_WORDS };

static const char *const integer_words[INTEGER_WORDS] = {"signed", "unsigned", "short", "long", "int", "char"};
static const char *const qualifier_words[QUALIFIER_KINDS] = {"const", "volatile", "restrict", "_Atomic"};

struct ctype *ctype_new(struct arena *arena, enum ctype_kind kind, const struct ctype *inner)
{
    struct ctype *type = arena_allocate(arena, sizeof *type);
    memset(type, 0, sizeof *type);
    type->kind = kind;
    type->inner = inner;
    return type;
}

static struct ctype *copied(struct arena *arena, const struct ctype *type)
{
    struct ctype *copy = arena_allocate(arena, sizeof *copy);
    *copy = *type;
    return copy;
}

const struct ctype *ctype_qualified(struct arena *arena, const struct ctype *type, unsigned qualifiers)
{
    if (qualifiers == 0 || type->kind == CTYPE_FUNCTION) {
        return type;
    }
    struct ctype *copy = copied(arena, type);
    if (type->kind == CTYPE_ARRAY) {
        copy->inner = ctype_qualified(arena, type->inner, qualifiers);
    } else {
        copy->qualifiers |= qualifiers;
    }
    return copy;
}

const struct ctype *ctype_unqualified(struct arena *arena, const struct ctype *type)
{
    unsigned kept = type->qualifiers & QUALIFIER_ATOMIC;
    if (type->qualifiers == kept) {
        return type;
    }
    struct ctype *copy = copied(arena, type);
    copy->qualifiers = kept;
    return copy;
}

const struct ctype *ctype_parameter(struct arena *arena, const struct ctype *type)
{
    if (type->kind == CTYPE_ARRAY) {
        return ctype_new(arena, CTYPE_POINTER, type->inner);
    }
    if (type->kind == CTYPE_FUNCTION) {
        return ctype_new(arena, CTYPE_POINTER, type);
    }
    return ctype_unqualified(arena, type);
}

static size_t integer_word(struct text word)
{
    for (size_t i = 0; i < INTEGER_WORDS; i++) {
        if (text_is(word, integer_words[i])) {
            return i;
        }
    }
    return INTEGER_WORDS;
}

static const char *integer_name(const size_t *seen)
{
    static const char *const spellings[][2] = {
        {"char", "unsigned char"}, {"signed char", "unsigned char"}, {"short", "unsigned short"},
        {"int", "unsigned int"},   {"long", "unsigned long"},        {"long long", "unsigned long long"},
    };
    enum { PLAIN_CHAR, SIGNED_CHAR, SHORT, INT, LONG, LONG_LONG };
    size_t base = seen[WORD_LONG_AT] >= 2 ? LONG_LONG : seen[WORD_LONG_AT] == 1 ? LONG : INT;
    base = seen[WORD_SHORT_AT] > 0 ? SHORT : base;
    if (seen[WORD_CHAR_AT] > 0) {
        base = seen[WORD_SIGNED_AT] > 0 ? SIGNED_CHAR : PLAIN_CHAR;
    }
    return spellings[base][seen[WORD_UNSIGNED_AT] > 0 ? 1 : 0];
}

static int compare_words(const void *left, const void *right)
{
    return text_compare(*(const struct text *)left, *(const struct text *)right);
}

static struct text joined_words(struct arena *arena, const struct list *words)
{
    struct text *sorted = arena_allocate(arena, (words->count + 1) * sizeof *sorted);
    size_t count = 0;
    for (size_t i = 0; i < words->count; i++) {
        struct text word = list_text(words, i);
        if (!text_is(word, "signed")) {
            sorted[count++] = word;
        }
    }
    qsort(sorted, count, sizeof *sorted, compare_words);
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < count; i++) {
        buffer_add_string(&out, i > 0 ? " " : "");
        buffer_add_text(&out, sorted[i]);
    }
    return buffer_text(&out);
}

struct text ctype_base_name(struct arena *arena, const struct list *words)
{
    size_t seen[INTEGER_WORDS] = {0};
    size_t others = 0;
    for (size_t i = 0; i < words->count; i++) {
        size_t index = integer_word(list_text(words, i));
        if (index < INTEGER_WORDS) {
            seen[index]++;
        } else {
            others++;
        }
    }
    return others == 0 ? text_of(integer_name(seen)) : joined_words(arena, words);
}

static void add_qualifiers(struct buffer *out, unsigned qualifiers, const char *between)
{
    bool first = true;
    for (size_t i = 0; i < QUALIFIER_KINDS; i++) {
        if ((qualifiers & (1U << i)) != 0) {
            buffer_add_string(out, first ? "" : between);
            buffer_add_string(out, qualifier_words[i]);
            first = false;
        }
    }
}

static struct text print_with(struct arena *arena, const struct ctype *type, struct text declarator);

static struct text base_text(struct arena *arena, const struct ctype *type, struct text declarator)
{
    struct buffer out;
    buffer_start(&out, arena);
    add_qualifiers(&out, type->qualifiers, " ");
    buffer_add_string(&out, type->qualifiers != 0 ? " " : "");
    buffer_add_text(&out, type->name);
    buffer_add_string(&out, declarator.length > 0 ? " " : "");
    buffer_add_text(&out, declarator);
    return buffer_text(&out);
}

static struct text pointer_declarator(struct arena *arena, const struct ctype *type, struct text declarator)
{
    bool wrapped = type->inner->kind == CTYPE_ARRAY || type->inner->kind == CTYPE_FUNCTION;
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_string(&out, wrapped ? "(*" : "*");
    add_qualifiers(&out, type->qualifiers, " ");
    buffer_add_string(&out, type->qualifiers != 0 && declarator.length > 0 ? " " : "");
    buffer_add_text(&out, declarator);
    buffer_add_string(&out, wrapped ? ")" : "");
    return buffer_text(&out);
}

static struct text array_declarator(struct arena *arena, const struct ctype *type, struct text declarator)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_text(&out, declarator);
    buffer_add_byte(&out, '[');
    buffer_add_text(&out, type->name);
    buffer_add_byte(&out, ']');
    return buffer_text(&out);
}

static void add_parameters(struct buffer *out, struct arena *arena, const struct ctype *type)
{
    for (size_t i = 0; i < type->parameter_count; i++) {
        buffer_add_string(out, i > 0 ? ", " : "");
        buffer_add_text(out, print_with(arena, type->parameters[i], text_of("")));
    }
    if (type->variadic) {
        buffer_add_string(out, type->parameter_count > 0 ? ", ..." : "...");
    }
    bool empty = type->parameter_count == 0 && !type->variadic;
    buffer_add_string(out, empty && !type->unprototyped ? "void" : "");
}

static struct text function_declarator(struct arena *arena, const struct ctype *type, struct text declarator)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_text(&out, declarator);
    buffer_add_byte(&out, '(');
    add_parameters(&out, arena, type);
    buffer_add_byte(&out, ')');
    buffer_add_string(&out, type->name.length > 0 ? " " : "");
    buffer_add_text(&out, type->name);
    return buffer_text(&out);
}

static struct text print_with(struct arena *arena, const struct ctype *type, struct text declarator)
{
    switch (type->kind) {
    case CTYPE_BASE:
        return base_text(arena, type, declarator);
    case CTYPE_POINTER:
        return print_with(arena, type->inner, pointer_declarator(arena, type, declarator));
    case CTYPE_ARRAY:
        return print_with(arena, type->inner, array_declarator(arena, type, declarator));
    case CTYPE_FUNCTION:
        return print_with(arena, type->inner, function_declarator(arena, type, declarator));
    }
    return declarator;
}

struct text ctype_print(struct arena *arena, const struct ctype *type)
{
    return print_with(arena, type, text_of(""));
}
