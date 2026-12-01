#include "unicode_normal.h"
#include "unicode_table.h"

#include <string.h>

static const unsigned long hangul_syllable_first = 0xAC00;
static const unsigned long hangul_leading_first = 0x1100;
static const unsigned long hangul_vowel_first = 0x1161;
static const unsigned long hangul_trailing_first = 0x11A7;
static const unsigned long hangul_leading_count = 19;
static const unsigned long hangul_vowel_count = 21;
static const unsigned long hangul_trailing_count = 28;

struct code_point_list {
    struct arena *arena;
    unsigned long *items;
    size_t count;
    size_t capacity;
};

struct composer {
    unsigned long *items;
    unsigned int *classes;
    bool *consumed;
    size_t count;
};

static void list_start(struct code_point_list *list, struct arena *arena, size_t capacity)
{
    list->arena = arena;
    list->items = arena_allocate(arena, (capacity + 1) * sizeof *list->items);
    list->count = 0;
    list->capacity = capacity + 1;
}

static void list_add(struct code_point_list *list, unsigned long code_point)
{
    if (list->count == list->capacity) {
        size_t capacity = list->capacity * 2;
        unsigned long *items = arena_allocate(list->arena, capacity * sizeof *items);
        memcpy(items, list->items, list->count * sizeof *items);
        list->items = items;
        list->capacity = capacity;
    }
    list->items[list->count] = code_point;
    list->count++;
}

static bool is_hangul_syllable(unsigned long code_point)
{
    return code_point >= hangul_syllable_first && code_point < hangul_syllable_first + hangul_leading_count * hangul_vowel_count * hangul_trailing_count;
}

static void decompose_hangul(struct code_point_list *out, unsigned long code_point)
{
    unsigned long index = code_point - hangul_syllable_first;
    list_add(out, hangul_leading_first + index / (hangul_vowel_count * hangul_trailing_count));
    list_add(out, hangul_vowel_first + index % (hangul_vowel_count * hangul_trailing_count) / hangul_trailing_count);
    if (index % hangul_trailing_count != 0) {
        list_add(out, hangul_trailing_first + index % hangul_trailing_count);
    }
}

static void decompose_into(struct code_point_list *out, unsigned long code_point, bool compatibility)
{
    if (is_hangul_syllable(code_point)) {
        decompose_hangul(out, code_point);
        return;
    }
    struct unicode_mapping mapping = unicode_decomposition(code_point, compatibility);
    if (mapping.count == 0) {
        list_add(out, code_point);
        return;
    }
    for (size_t i = 0; i < mapping.count; i++) {
        decompose_into(out, mapping.items == NULL ? mapping.single : mapping.items[i], compatibility);
    }
}

static void swap_down(struct composer *composer, size_t index)
{
    unsigned long code_point = composer->items[index];
    unsigned int combining_class = composer->classes[index];
    composer->items[index] = composer->items[index - 1];
    composer->classes[index] = composer->classes[index - 1];
    composer->items[index - 1] = code_point;
    composer->classes[index - 1] = combining_class;
}

static void order_canonically(struct composer *composer)
{
    for (size_t i = 1; i < composer->count; i++) {
        size_t j = i;
        while (j > 0 && composer->classes[j] != 0 && composer->classes[j - 1] > composer->classes[j]) {
            swap_down(composer, j);
            j--;
        }
    }
}

static bool combine_next(struct composer *composer, size_t index, unsigned long *composed, unsigned int *blocking_class)
{
    unsigned int next_class = composer->classes[index];
    if (*blocking_class != 0 && (next_class == 0 || *blocking_class >= next_class)) {
        return next_class != 0;
    }
    unsigned long pair = unicode_composition(*composed, composer->items[index]);
    if (pair == 0) {
        *blocking_class = next_class;
        return next_class != 0;
    }
    *composed = pair;
    composer->consumed[index] = true;
    return unicode_starts_composition(pair);
}

static unsigned long compose_starting_at(struct composer *composer, size_t base)
{
    unsigned long composed = composer->items[base];
    unsigned int blocking_class = 0;
    size_t index = base + 1;
    while (index < composer->count && combine_next(composer, index, &composed, &blocking_class)) {
        index++;
    }
    return composed;
}

static bool is_hangul_leading(unsigned long code_point)
{
    return code_point >= hangul_leading_first && code_point < hangul_leading_first + hangul_leading_count;
}

static bool is_hangul_vowel(unsigned long code_point)
{
    return code_point >= hangul_vowel_first && code_point < hangul_vowel_first + hangul_vowel_count;
}

static bool is_hangul_trailing(unsigned long code_point)
{
    return code_point > hangul_trailing_first && code_point < hangul_trailing_first + hangul_trailing_count;
}

static size_t compose_hangul(const struct composer *composer, size_t index, struct code_point_list *out)
{
    unsigned long leading = composer->items[index] - hangul_leading_first;
    unsigned long vowel = composer->items[index + 1] - hangul_vowel_first;
    unsigned long syllable = hangul_syllable_first + (leading * hangul_vowel_count + vowel) * hangul_trailing_count;
    size_t next = index + 2;
    if (next < composer->count && is_hangul_trailing(composer->items[next])) {
        syllable += composer->items[next] - hangul_trailing_first;
        next++;
    }
    list_add(out, syllable);
    return next;
}

static size_t compose_one(struct composer *composer, size_t index, struct code_point_list *out)
{
    unsigned long code_point = composer->items[index];
    if (is_hangul_leading(code_point) && index + 1 < composer->count && is_hangul_vowel(composer->items[index + 1])) {
        return compose_hangul(composer, index, out);
    }
    list_add(out, unicode_starts_composition(code_point) ? compose_starting_at(composer, index) : code_point);
    return index + 1;
}

static void compose_all(struct composer *composer, struct code_point_list *out)
{
    size_t index = 0;
    while (index < composer->count) {
        if (composer->consumed[index]) {
            index++;
        } else {
            index = compose_one(composer, index, out);
        }
    }
}

static struct composer composer_of(struct arena *arena, struct code_point_list decomposed)
{
    struct composer composer = {decomposed.items, NULL, NULL, decomposed.count};
    composer.classes = arena_allocate(arena, (decomposed.count + 1) * sizeof *composer.classes);
    composer.consumed = arena_allocate(arena, decomposed.count + 1);
    for (size_t i = 0; i < decomposed.count; i++) {
        composer.classes[i] = unicode_combining_class(decomposed.items[i]);
        composer.consumed[i] = false;
    }
    return composer;
}

struct code_points unicode_normalize(struct arena *arena, struct code_points input, bool compatibility)
{
    struct code_point_list decomposed;
    list_start(&decomposed, arena, input.count + input.count / 2);
    for (size_t i = 0; i < input.count; i++) {
        decompose_into(&decomposed, input.items[i], compatibility);
    }
    struct composer composer = composer_of(arena, decomposed);
    order_canonically(&composer);
    struct code_point_list composed;
    list_start(&composed, arena, decomposed.count);
    compose_all(&composer, &composed);
    struct code_points result = {composed.items, composed.count};
    return result;
}
