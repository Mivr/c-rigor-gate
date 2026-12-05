#include "item_work.h"

struct work item_work_open(struct work outer, struct arena *arena)
{
    arena_open(arena);
    return (struct work){arena, outer.failure};
}

void item_work_close(struct work outer, struct arena *arena)
{
    struct text message = outer.failure->message;
    if (outer.failure->raised) {
        outer.failure->message.bytes = arena_copy(outer.arena, message.bytes, message.length);
    }
    arena_close(arena);
}
