#ifndef RIGOR_SCAN_WORK_H
#define RIGOR_SCAN_WORK_H

#include "arena.h"
#include "buffer.h"
#include "failure.h"

struct work {
    struct arena *arena;
    struct failure *failure;
};

struct list {
    void *items;
    size_t count;
    size_t capacity;
};

void *list_add(struct arena *arena, struct list *list, size_t item_size);
void list_add_text(struct arena *arena, struct list *list, struct text value);
struct text list_text(const struct list *list, size_t index);
bool work_fail(struct work work, const char *kind, const struct buffer *message);
bool work_fail_literal(struct work work, const char *kind, const char *message);

#endif
