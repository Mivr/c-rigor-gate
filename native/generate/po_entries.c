#include "po_entries.h"

#include "po_error.h"
#include "po_header.h"

void po_entries_start(struct arena *arena, struct po_entries *entries, size_t capacity)
{
    entries->items = arena_allocate(arena, (capacity + 1) * sizeof *entries->items);
    entries->count = 0;
    entries->positions = json_new(arena, JSON_OBJECT);
}

bool po_entries_add(struct work work, struct text file_name, struct po_entries *entries, const struct po_entry *entry)
{
    if (json_get(entries->positions, entry->msgid) != NULL) {
        struct po_place place = {.path = file_name, .line = entry->line, .msgid = &entry->msgid};
        return po_fail_literal(work, &place, "msgid repeated in the same file");
    }
    json_put(work.arena, entries->positions, entry->msgid, json_integer(work.arena, (long long)entries->count));
    if (entry->msgid.length == 0) {
        return po_header_check(work, file_name, entry);
    }
    entries->items[entries->count++] = *entry;
    return true;
}

const struct po_entry *po_find(const struct po_entries *entries, struct text msgid)
{
    const struct json_value *position = msgid.length > 0 ? json_get(entries->positions, msgid) : NULL;
    return position == NULL ? NULL : &entries->items[position->integer];
}
