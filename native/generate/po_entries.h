#ifndef RIGOR_PO_ENTRIES_H
#define RIGOR_PO_ENTRIES_H

#include "json.h"
#include "work.h"

struct po_entry {
    struct text msgid;
    struct text msgstr;
    size_t line;
};

struct po_entries {
    struct po_entry *items;
    size_t count;
    struct json_value *positions;
};

void po_entries_start(struct arena *arena, struct po_entries *entries, size_t capacity);
bool po_entries_add(struct work work, struct text file_name, struct po_entries *entries, const struct po_entry *entry);
const struct po_entry *po_find(const struct po_entries *entries, struct text msgid);

#endif
