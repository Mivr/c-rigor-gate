#include "work.h"

#include <string.h>

enum { LIST_FIRST_CAPACITY = 8 };

void *list_add(struct arena *arena, struct list *list, size_t item_size)
{
    if (list->count == list->capacity) {
        size_t capacity = list->capacity == 0 ? LIST_FIRST_CAPACITY : list->capacity * 2;
        void *items = arena_allocate(arena, capacity * item_size);
        if (list->count > 0) {
            memcpy(items, list->items, list->count * item_size);
        }
        list->items = items;
        list->capacity = capacity;
    }
    unsigned char *bytes = list->items;
    void *item = bytes + list->count * item_size;
    memset(item, 0, item_size);
    list->count++;
    return item;
}

void list_add_text(struct arena *arena, struct list *list, struct text value)
{
    struct text *item = list_add(arena, list, sizeof *item);
    *item = value;
}

struct text list_text(const struct list *list, size_t index)
{
    const struct text *texts = list->items;
    return texts[index];
}

bool work_fail(struct work work, const char *kind, const struct buffer *message)
{
    return failure_raise(work.failure, kind, buffer_text(message));
}

bool work_fail_literal(struct work work, const char *kind, const char *message)
{
    return failure_raise(work.failure, kind, text_of(message));
}
