#include "catalog.h"

#include <string.h>

static void read_part(struct catalog_reader *reader, size_t pointer, struct catalog_part *part)
{
    const struct catalog_object *array = NULL;
    part->unit = reader->object->unit;
    part->rows = NULL;
    part->count = 0;
    if (catalog_read_pointer(reader, pointer, OBJECT_FIELDS, &array) && array != NULL) {
        catalog_rows_read(reader->scan, array, part);
    }
    catalog_read_count(reader, pointer + 1, array, part->count);
}

static void read_words(struct catalog_reader *reader, struct catalog_entry *entry)
{
    unsigned border = 0;
    unsigned use = 0;
    unsigned tail = 0;
    catalog_read_word(reader, ENTRY_BORDER, &border);
    catalog_read_word(reader, ENTRY_USE, &use);
    catalog_read_word(reader, ENTRY_TAIL, &tail);
    entry->border = border;
    entry->use = use;
    entry->tail = (enum catalog_tail)tail;
}

static void read_entry(struct catalog_reader *reader, struct catalog_entry *entry)
{
    read_words(reader, entry);
    catalog_read_unsigned(reader, ENTRY_FIXED_BYTES, &entry->fixed_bytes);
    catalog_read_unsigned(reader, ENTRY_TAIL_MAX_BYTES, &entry->tail_max);
    catalog_read_unsigned(reader, ENTRY_TAIL_RECORD_BYTES, &entry->record_bytes);
    read_part(reader, ENTRY_FIELDS, &entry->fixed);
    read_part(reader, ENTRY_TAIL_FIELDS, &entry->record);
    catalog_part_check(reader->scan, &entry->fixed, false);
    catalog_part_check(reader->scan, &entry->record, true);
}

static struct catalog_entry *new_entry(struct catalog_scan *scan, const struct catalog_object *object)
{
    struct catalog_entry *entry = arena_allocate(scan->work.arena, sizeof *entry);
    memset(entry, 0, sizeof *entry);
    entry->object = object;
    entry->name = text_of("");
    return entry;
}

static struct catalog_entry *read_before(const struct catalog_scan *scan, const struct catalog_object *object)
{
    struct catalog_entry *const *entries = scan->entries.items;
    for (size_t i = 0; i < scan->entries.count; i++) {
        if (entries[i]->object == object) {
            return entries[i];
        }
    }
    return NULL;
}

struct catalog_entry *catalog_entry_read(struct catalog_scan *scan, const struct catalog_object *object)
{
    struct catalog_entry *known = read_before(scan, object);
    if (known != NULL) {
        return known;
    }
    struct catalog_entry *entry = new_entry(scan, object);
    struct catalog_reader reader = {scan, object, 0, {{0, 0}}, {false}};
    size_t before = scan->findings->count;
    *(struct catalog_entry **)list_add(scan->work.arena, &scan->entries, sizeof entry) = entry;
    catalog_check_contract(scan, object->unit);
    catalog_check_array(scan, object, 0);
    if (catalog_reader_open(&reader, object->body) && catalog_read_string(&reader, ENTRY_NAME, &entry->name)) {
        scan->current = entry->name;
        read_entry(&reader, entry);
        catalog_entry_rules(scan, entry);
    }
    entry->clean = scan->findings->count == before;
    entry->hash = entry->clean ? catalog_entry_hash(scan->work.arena, entry) : (struct text){"", 0};
    return entry;
}
