#include "mutant_ids.h"

#include "latin1.h"
#include "name_table.h"
#include "pytext.h"
#include "sha256.h"

#include <stdlib.h>

enum { ID_LENGTH = 16 };

static const char *const mutation_names[] = {
    "relational",   "arithmetic",         "logical",       "not-removal",   "compound-assignment", "increment",    "integer-literal", "condition",
    "return-value", "statement-deletion", "function-body", "enum-constant", "string-literal",      "char-literal",        "named-constant",
};

static int compare_sizes(size_t left, size_t right)
{
    return (left > right) - (left < right);
}

static int compare_mutants(const void *left, const void *right)
{
    const struct mutant *first = left;
    const struct mutant *second = right;
    int order = compare_sizes(first->span.begin, second->span.begin);
    order = order != 0 ? order : compare_sizes(first->span.end, second->span.end);
    order = order != 0 ? order : text_compare(first->replacement, second->replacement);
    order = order != 0 ? order : (int)first->mutation - (int)second->mutation;
    return order != 0 ? order : compare_sizes(first->order, second->order);
}

static bool is_same_change(const struct mutant *left, const struct mutant *right)
{
    bool same = left->span.begin == right->span.begin && left->span.end == right->span.end;
    return same && text_equal(left->replacement, right->replacement);
}

static struct text group_of(struct arena *arena, const struct mutant *mutant)
{
    const struct text parts[] = {mutant->function, text_of(mutation_names[mutant->mutation]), mutant->original, mutant->replacement,
                                 mutant->body_hash};
    struct buffer key;
    buffer_start(&key, arena);
    for (size_t i = 0; i < sizeof parts / sizeof parts[0]; i++) {
        buffer_add_text(&key, parts[i]);
        buffer_add_byte(&key, '\0');
    }
    return buffer_text(&key);
}

static struct text ordinal_key(struct arena *arena, const struct mutant *mutant, struct text group)
{
    struct buffer key;
    buffer_start(&key, arena);
    buffer_add_unsigned(&key, mutant->function.length);
    buffer_add_byte(&key, ' ');
    buffer_add_unsigned(&key, mutant->original.length);
    buffer_add_byte(&key, ' ');
    buffer_add_text(&key, group);
    return buffer_text(&key);
}

static struct text material_of(struct arena *arena, struct text file, struct text group, size_t ordinal)
{
    struct buffer material;
    buffer_start(&material, arena);
    buffer_add_text(&material, file);
    buffer_add_byte(&material, '\0');
    buffer_add_text(&material, group);
    buffer_add_unsigned(&material, ordinal);
    return buffer_text(&material);
}

static bool id_of(struct work work, struct text material, struct text *identity)
{
    struct text bytes;
    if (!latin1_encode(work, material, &bytes)) {
        return false;
    }
    struct buffer hash;
    buffer_start(&hash, work.arena);
    sha256_hex(&hash, bytes);
    *identity = text_slice(buffer_text(&hash), 0, ID_LENGTH);
    return true;
}

static struct json_value *render(struct arena *arena, const struct mutant *mutant, struct text file, struct text identity)
{
    struct json_value *object = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, object, "id", json_string(arena, identity));
    json_put_literal(arena, object, "file", json_string(arena, file));
    json_put_literal(arena, object, "begin_offset", json_integer(arena, (long long)mutant->span.begin));
    json_put_literal(arena, object, "end_offset", json_integer(arena, (long long)mutant->span.end));
    json_put_literal(arena, object, "original", json_string(arena, mutant->original));
    json_put_literal(arena, object, "replacement", json_string(arena, mutant->replacement));
    json_put_literal(arena, object, "operator", json_literal(arena, mutation_names[mutant->mutation]));
    json_put_literal(arena, object, "function", json_string(arena, mutant->function));
    json_put_literal(arena, object, "line", json_integer(arena, (long long)mutant->line));
    return object;
}

bool mutant_ids_render(struct generator *generator, struct text file, struct json_value *rendered)
{
    struct arena *arena = generator->work.arena;
    struct mutant *mutants = generator->mutants.items;
    size_t count = generator->mutants.count;
    if (count > 1) {
        qsort(mutants, count, sizeof *mutants, compare_mutants);
    }
    struct json_value *ordinals = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < count; i++) {
        if (i > 0 && is_same_change(&mutants[i - 1], &mutants[i])) {
            continue;
        }
        struct text group = group_of(arena, &mutants[i]);
        size_t ordinal = name_table_count(arena, ordinals, ordinal_key(arena, &mutants[i], group));
        struct text identity;
        if (!id_of(generator->work, material_of(arena, file, group, ordinal), &identity)) {
            return false;
        }
        json_append(arena, rendered, render(arena, &mutants[i], file, identity));
    }
    return true;
}
