#ifndef RIGOR_TEXT_SET_H
#define RIGOR_TEXT_SET_H

#include "arena.h"
#include "json.h"
#include "text.h"

struct text_set {
    struct text *items;
    size_t count;
};

void text_sort(struct text *items, size_t count);
bool text_set_build(struct arena *arena, const struct text *items, size_t count, struct text_set *set);
bool text_set_has(const struct text_set *set, struct text value);
size_t text_set_position(const struct text_set *set, struct text value);
bool text_set_is_subset(const struct text_set *part, const struct text_set *whole);
struct text_set text_set_minus(struct arena *arena, const struct text_set *left, const struct text_set *right);
struct text_set text_set_join(struct arena *arena, const struct text_set *left, const struct text_set *right);
struct text_set text_set_meet(struct arena *arena, const struct text_set *left, const struct text_set *right);
size_t text_first_repeat(struct arena *arena, const struct text *items, size_t count);
struct text_set text_set_of_literals(struct arena *arena, const char *const *literals, size_t count);
struct json_value *text_set_json(struct arena *arena, const struct text_set *set);

#endif
