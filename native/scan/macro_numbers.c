#include "macro_numbers.h"

#include "directives.h"
#include "lexer.h"
#include "names.h"
#include "pytext.h"

enum { MACRO_DEPTH = 16 };

static const char *const counting_macros[] = {"__LINE__", "__COUNTER__", "__INCLUDE_LEVEL__"};

bool point_in_product(const struct point *point)
{
    const struct unit_file *file = point->file;
    return file != NULL && !file->gate && !file->system && file->vendor_library.length == 0;
}

static bool is_word_byte(char byte)
{
    bool letter = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z');
    return letter || (byte >= '0' && byte <= '9') || byte == '_';
}

static size_t word_end(struct text source, size_t start)
{
    size_t end = start;
    while (end < source.length && is_word_byte(source.bytes[end])) {
        end++;
    }
    return end;
}

static void add_definitions(struct unit_files *files, struct macro_table *table, const struct list *lines)
{
    struct arena *arena = files->work.arena;
    const struct logical_line *items = lines->items;
    for (size_t i = 0; i < lines->count; i++) {
        struct definition definition;
        if (!directive_definition(items[i].text, &definition) || definition.undefines || definition.name.length == 0) {
            continue;
        }
        if (id_map_add(arena, &table->by_name, names_add(files->names, definition.name), (unsigned)table->bodies.count)) {
            list_add_text(arena, &table->bodies, definition.rest);
        }
    }
}

void macro_table_build(struct unit_files *files, const struct text_set *paths, struct macro_table *table)
{
    table->built = true;
    for (size_t i = 0; i < paths->count; i++) {
        struct unit_file *file = unit_files_find(files, paths->items[i]);
        struct point place = {file, NO_LINE, NO_LINE};
        struct list lines = {NULL, 0, 0};
        if (point_in_product(&place) && unit_files_read(files, file) && logical_lines(files->work, file->source.data, &lines)) {
            add_definitions(files, table, &lines);
        }
    }
}

static bool is_counting_macro(struct text name)
{
    for (size_t i = 0; i < sizeof counting_macros / sizeof counting_macros[0]; i++) {
        if (text_is(name, counting_macros[i])) {
            return true;
        }
    }
    return false;
}

static bool name_makes_number(const struct unit_files *files, const struct macro_table *table, struct text name, int depth);

static bool body_makes_number(const struct unit_files *files, const struct macro_table *table, struct text body, int depth)
{
    if (text_contains(body, "##")) {
        return true;
    }
    size_t start = 0;
    while (start < body.length) {
        size_t end = word_end(body, start);
        bool word = end > start && !(body.bytes[start] >= '0' && body.bytes[start] <= '9');
        if (word && name_makes_number(files, table, text_slice(body, start, end), depth)) {
            return true;
        }
        start = end > start ? end : start + 1;
    }
    return false;
}

static bool name_makes_number(const struct unit_files *files, const struct macro_table *table, struct text name, int depth)
{
    if (is_counting_macro(name)) {
        return true;
    }
    unsigned key = names_find(files->names, name);
    unsigned *index = depth > 0 && key != NAME_NONE ? id_map_value(&table->by_name, key) : NULL;
    return index != NULL && body_makes_number(files, table, list_text(&table->bodies, *index), depth - 1);
}

bool macro_makes_number(struct unit_files *files, const struct macro_table *table, const struct point *expansion)
{
    struct unit_file *file = expansion->file;
    if (!point_in_product(expansion) || !unit_files_read(files, file) || expansion->offset < 0) {
        return false;
    }
    struct text source = file->source.data;
    size_t start = (size_t)expansion->offset;
    size_t end = start < source.length ? word_end(source, start) : start;
    return end > start && name_makes_number(files, table, text_slice(source, start, end), MACRO_DEPTH);
}
