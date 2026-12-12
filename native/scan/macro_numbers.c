#include "macro_numbers.h"

#include "directives.h"
#include "lexer.h"
#include "macro_calls.h"
#include "names.h"
#include "pytext.h"

enum { MACRO_DEPTH = 256 };

static const char *const counting_macros[] = {"__LINE__", "__COUNTER__", "__INCLUDE_LEVEL__"};

struct macro_body {
    struct text text;
    unsigned next;
};

struct macro_walk {
    struct unit_files *files;
    const struct macro_table *table;
    struct id_map seen;
    const struct node *literal;
};

bool point_in_product(const struct point *point)
{
    const struct unit_file *file = point->file;
    return file != NULL && !file->gate && !file->system && file->vendor_library.length == 0;
}

static void add_definition(struct unit_files *files, struct macro_table *table, const struct definition *definition)
{
    struct arena *arena = files->work.arena;
    unsigned key = names_add(files->names, definition->name);
    struct macro_body *body = list_add(arena, &table->bodies, sizeof *body);
    unsigned index = (unsigned)table->bodies.count;
    unsigned *first = id_map_value(&table->by_name, key);
    body->text = definition->rest;
    body->next = first != NULL ? *first : 0;
    if (first != NULL) {
        *first = index;
    } else {
        id_map_add(arena, &table->by_name, key, index);
    }
}

static void add_definitions(struct unit_files *files, struct macro_table *table, const struct list *lines)
{
    const struct logical_line *items = lines->items;
    for (size_t i = 0; i < lines->count; i++) {
        struct definition definition;
        if (directive_definition(items[i].text, &definition) && !definition.undefines && definition.name.length > 0) {
            add_definition(files, table, &definition);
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

static bool text_makes_number(struct macro_walk *walk, struct text text, int depth);

static bool definitions_make_number(struct macro_walk *walk, unsigned index, int depth)
{
    const struct macro_body *bodies = walk->table->bodies.items;
    for (; index != 0; index = bodies[index - 1].next) {
        if (text_makes_number(walk, bodies[index - 1].text, depth)) {
            return true;
        }
    }
    return false;
}

static bool name_makes_number(struct macro_walk *walk, struct text name, int depth)
{
    unsigned key = names_find(walk->files->names, name);
    unsigned *first = key != NAME_NONE ? id_map_value(&walk->table->by_name, key) : NULL;
    if (first == NULL || id_map_has(&walk->seen, key)) {
        return false;
    }
    if (depth == 0) {
        return true;
    }
    unsigned index = *first;
    id_map_add(walk->files->work.arena, &walk->seen, key, 0);
    return definitions_make_number(walk, index, depth - 1);
}

static bool word_makes_number(struct macro_walk *walk, struct text word, int depth)
{
    if (word.bytes[0] >= '0' && word.bytes[0] <= '9') {
        return number_word_matches(word, walk->literal);
    }
    return is_counting_macro(word) || name_makes_number(walk, word, depth);
}

static bool text_makes_number(struct macro_walk *walk, struct text text, int depth)
{
    if (text_contains(text, "##")) {
        return true;
    }
    size_t start = 0;
    while (start < text.length) {
        size_t end = macro_word_end(text, start);
        if (end > start && word_makes_number(walk, text_slice(text, start, end), depth)) {
            return true;
        }
        start = end > start ? end : start + 1;
    }
    return false;
}

bool macro_makes_number(struct unit_files *files, const struct macro_table *table, const struct node *literal)
{
    const struct point *expansion = &literal->begin.expansion;
    if (!point_in_product(expansion)) {
        return false;
    }
    if (!unit_files_read(files, expansion->file) || expansion->offset < 0) {
        return true;
    }
    struct text call = macro_call_text(expansion->file->source.data, (size_t)expansion->offset);
    struct macro_walk walk = {files, table, {{NULL, 0, 0}, NULL, 0}, literal};
    return call.length == 0 || text_makes_number(&walk, call, MACRO_DEPTH);
}
