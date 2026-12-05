#include "catalog.h"

#include "sha256.h"

static void add_field_line(struct buffer *canonical, const char *word, const struct catalog_field *field, size_t number)
{
    buffer_add_string(canonical, word);
    buffer_add_byte(canonical, ' ');
    buffer_add_text(canonical, field->name);
    buffer_add_byte(canonical, ' ');
    buffer_add_text(canonical, field->spelling);
    buffer_add_byte(canonical, ' ');
    buffer_add_unsigned(canonical, number);
    if (!field->is_tail) {
        buffer_add_byte(canonical, ' ');
        buffer_add_unsigned(canonical, field->size);
    }
    buffer_add_byte(canonical, '\n');
}

static void add_tail_lines(struct buffer *canonical, const struct catalog_entry *entry, const struct catalog_field *tail)
{
    buffer_add_string(canonical, "tail ");
    buffer_add_text(canonical, tail->name);
    buffer_add_byte(canonical, ' ');
    buffer_add_text(canonical, tail->spelling);
    buffer_add_byte(canonical, ' ');
    buffer_add_unsigned(canonical, (size_t)entry->row.tail_max);
    buffer_add_byte(canonical, ' ');
    buffer_add_text(canonical, entry->row.tail_kind);
    buffer_add_byte(canonical, ' ');
    buffer_add_text(canonical, entry->row.tail_count);
    buffer_add_byte(canonical, '\n');
    const struct catalog_field *fields = entry->record == NULL ? NULL : entry->record->fields.items;
    for (size_t i = 0; fields != NULL && i < entry->record->fields.count; i++) {
        add_field_line(canonical, "record", &fields[i], fields[i].offset);
    }
}

struct text catalog_entry_hash(struct arena *arena, const struct catalog_entry *entry)
{
    const struct catalog_field *fields = entry->fields.items;
    const struct catalog_field *tail = NULL;
    struct buffer canonical;
    buffer_start(&canonical, arena);
    buffer_add_string(&canonical, "catalog-entry 2\nname ");
    buffer_add_text(&canonical, entry->row.name);
    buffer_add_byte(&canonical, '\n');
    for (size_t i = 0; i < entry->fields.count; i++) {
        tail = fields[i].is_tail ? &fields[i] : tail;
        if (!fields[i].is_tail) {
            add_field_line(&canonical, "field", &fields[i], fields[i].offset);
        }
    }
    if (tail == NULL) {
        buffer_add_string(&canonical, "tail none\n");
    } else {
        add_tail_lines(&canonical, entry, tail);
    }
    return sha256_text(arena, buffer_text(&canonical));
}
