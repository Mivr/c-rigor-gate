#include "structure_decide.h"
#include "structure_spelling.h"

#include <stdlib.h>
#include <string.h>

enum { DEEPEST = 16, MEMO_DEPTHS = 18 };

static const char *const plain_names[] = {"int", "long", "short", "signed", "unsigned"};

struct typedef_entry {
    struct text name;
    struct text *types;
    size_t count;
    signed char plain[MEMO_DEPTHS];
    signed char returned[MEMO_DEPTHS];
    signed char contributed[MEMO_DEPTHS];
};

struct typedefs {
    struct arena *arena;
    struct typedef_entry *items;
    size_t count;
};

struct typedef_pair {
    struct text name;
    struct text type;
};

static int compare_pairs(const void *left, const void *right)
{
    const struct typedef_pair *first = left;
    const struct typedef_pair *second = right;
    int order = text_compare(first->name, second->name);
    return order != 0 ? order : text_compare(first->type, second->type);
}

static size_t typedef_pairs(struct arena *arena, const struct structure_unit *unit, struct typedef_pair **pairs)
{
    *pairs = arena_allocate(arena, (unit->declared_types.count + 1) * sizeof **pairs);
    size_t count = 0;
    for (size_t i = 0; i < unit->declared_types.count; i++) {
        const struct structure_fact *decl = &unit->declared_types.items[i];
        if (text_is(decl->kind, "typedef")) {
            struct typedef_pair pair = {decl->name, decl->target};
            (*pairs)[count++] = pair;
        }
    }
    qsort(*pairs, count, sizeof **pairs, compare_pairs);
    return count;
}

static void typedef_map(struct arena *arena, const struct structure_unit *unit, struct typedefs *map)
{
    struct typedef_pair *pairs = NULL;
    size_t count = typedef_pairs(arena, unit, &pairs);
    struct text *types = arena_allocate(arena, (count + 1) * sizeof *types);
    map->arena = arena;
    map->items = arena_allocate(arena, (count + 1) * sizeof *map->items);
    map->count = 0;
    for (size_t i = 0; i < count; i++) {
        struct typedef_entry *last = map->count == 0 ? NULL : &map->items[map->count - 1];
        if (last == NULL || !text_equal(last->name, pairs[i].name)) {
            last = &map->items[map->count++];
            memset(last, -1, sizeof *last);
            last->name = pairs[i].name;
            last->types = types;
            last->count = 0;
        } else if (text_equal(last->types[last->count - 1], pairs[i].type)) {
            continue;
        }
        last->count++;
        *types++ = pairs[i].type;
    }
}

static struct typedef_entry *lookup(const struct typedefs *map, struct text name)
{
    size_t low = 0;
    size_t high = map->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = text_compare(map->items[middle].name, name);
        if (order == 0) {
            return &map->items[middle];
        }
        low = order < 0 ? middle + 1 : low;
        high = order < 0 ? high : middle;
    }
    return NULL;
}

static bool is_plain_word(struct text word)
{
    for (size_t i = 0; i < 5; i++) {
        if (text_is(word, plain_names[i])) {
            return true;
        }
    }
    return false;
}

static bool is_plain(const struct typedefs *map, struct text spelled, size_t depth);

static bool plain_name(const struct typedefs *map, struct typedef_entry *entry, size_t depth)
{
    if (depth > DEEPEST) {
        return false;
    }
    if (entry->plain[depth] < 0) {
        bool plain = false;
        for (size_t i = 0; i < entry->count && !plain; i++) {
            plain = is_plain(map, entry->types[i], depth);
        }
        entry->plain[depth] = plain ? 1 : 0;
    }
    return entry->plain[depth] == 1;
}

static bool all_plain(const struct text *words, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (!is_plain_word(words[i])) {
            return false;
        }
    }
    return true;
}

static bool tag_word(struct text word)
{
    return text_is(word, "struct") || text_is(word, "union") || text_is(word, "enum");
}

static bool is_plain(const struct typedefs *map, struct text spelled, size_t depth)
{
    spelled = spelling_without_atomic(map->arena, spelled);
    if (spelling_has(spelled, '*') || spelling_has(spelled, '(') || depth > DEEPEST) {
        return false;
    }
    struct text bare = spelling_without_arrays(map->arena, spelled);
    struct text *words = arena_allocate(map->arena, (bare.length + 1) * sizeof *words);
    size_t count = spelling_words(bare, words, bare.length + 1);
    if (count == 0 || tag_word(words[0])) {
        return false;
    }
    if (all_plain(words, count)) {
        return true;
    }
    struct typedef_entry *entry = count == 1 ? lookup(map, words[0]) : NULL;
    return entry != NULL && plain_name(map, entry, depth + 1);
}

static bool returned_plain(const struct typedefs *map, struct text spelled, size_t depth);

static void returned_text(const struct typedefs *map, struct typedef_entry *entry, size_t depth, struct text text)
{
    const char *paren = text.length > 0 ? memchr(text.bytes, '(', text.length) : NULL;
    if (paren == NULL) {
        bool plain = returned_plain(map, text, depth + 1);
        entry->contributed[depth] = 1;
        entry->returned[depth] = (signed char)(entry->returned[depth] == 1 || plain);
        return;
    }
    struct text head = spelling_strip((struct text){text.bytes, (size_t)(paren - text.bytes)}, true);
    struct text after = spelling_strip((struct text){paren + 1, text.length - (size_t)(paren - text.bytes) - 1}, false);
    if (head.length > 0 && !(after.length > 0 && after.bytes[0] == '*')) {
        bool plain = is_plain(map, head, 0);
        entry->contributed[depth] = 1;
        entry->returned[depth] = (signed char)(entry->returned[depth] == 1 || plain);
    }
}

static bool returned_plain(const struct typedefs *map, struct text spelled, size_t depth)
{
    struct text words[2];
    size_t count = spelling_words(spelled, words, 2);
    struct typedef_entry *entry = count == 1 ? lookup(map, words[0]) : NULL;
    if (spelling_has(spelled, '*') || spelling_has(spelled, '(') || entry == NULL || depth > DEEPEST) {
        return is_plain(map, spelled, 0);
    }
    if (entry->contributed[depth] < 0) {
        entry->contributed[depth] = 0;
        entry->returned[depth] = 0;
        for (size_t i = 0; i < entry->count; i++) {
            returned_text(map, entry, depth, entry->types[i]);
        }
    }
    return entry->contributed[depth] == 1 ? entry->returned[depth] == 1 : is_plain(map, spelled, 0);
}

struct int_row {
    size_t module;
    const struct structure_fact *decl;
    size_t order;
};

static int compare_keys(const struct int_row *first, const struct int_row *second)
{
    int order = (first->module > second->module) - (first->module < second->module);
    order = order != 0 ? order : text_compare(first->decl->file, second->decl->file);
    order = order != 0 ? order : structure_line_compare(first->decl->line, second->decl->line);
    order = order != 0 ? order : text_compare(first->decl->name, second->decl->name);
    return order != 0 ? order : text_compare(first->decl->kind, second->decl->kind);
}

static int compare_rows(const void *left, const void *right)
{
    const struct int_row *first = left;
    const struct int_row *second = right;
    int order = compare_keys(first, second);
    return order != 0 ? order : (first->order > second->order) - (first->order < second->order);
}

static bool is_main(const struct structure_fact *decl)
{
    const char *hash = decl->name.length > 0 ? memchr(decl->name.bytes, '#', decl->name.length) : NULL;
    struct text head = {decl->name.bytes, hash == NULL ? decl->name.length : (size_t)(hash - decl->name.bytes)};
    return (text_is(decl->kind, "return") || text_is(decl->kind, "param")) && text_is(head, "main");
}

static size_t unit_rows(struct arena *arena, size_t module, const struct structure_unit *unit, struct int_row *rows)
{
    struct typedefs map;
    typedef_map(arena, unit, &map);
    size_t count = 0;
    for (size_t i = 0; i < unit->declared_types.count; i++) {
        const struct structure_fact *decl = &unit->declared_types.items[i];
        if (text_is(decl->kind, "typedef") || is_main(decl)) {
            continue;
        }
        bool plain = text_is(decl->kind, "return") ? returned_plain(&map, decl->target, 0) : is_plain(&map, decl->target, 0);
        if (plain) {
            struct int_row row = {module, decl, 0};
            rows[count++] = row;
        }
    }
    return count;
}

static void plain_finding(struct structure_model *model, const struct int_row *row)
{
    const struct structure_fact *decl = row->decl;
    struct json_value *finding = structure_finding(model, "plain-integer-type", SEVERITY_ERROR);
    structure_put(model, finding, "module", model->graded[row->module]->label);
    structure_put(model, finding, "file", decl->file);
    structure_put_value(model, finding, "line", decl->line);
    structure_put(model, finding, "name", decl->name);
    structure_put(model, finding, "where", decl->kind);
    structure_put(model, finding, "type", decl->target);
}

static void plain_findings(struct structure_model *model)
{
    size_t total = 0;
    for (size_t i = 0; i < model->unit_count; i++) {
        total += model->units[i].unit->declared_types.count;
    }
    struct int_row *rows = arena_allocate(model->arena, (total + 1) * sizeof *rows);
    size_t count = 0;
    for (size_t i = 0; i < model->unit_count; i++) {
        count += unit_rows(model->arena, model->units[i].module, model->units[i].unit, rows + count);
    }
    for (size_t i = 0; i < count; i++) {
        rows[i].order = i;
    }
    qsort(rows, count, sizeof *rows, compare_rows);
    for (size_t i = 0; i < count; i++) {
        if (i == 0 || compare_keys(&rows[i - 1], &rows[i]) != 0) {
            plain_finding(model, &rows[i]);
        }
    }
}

void structure_integer_findings(struct structure_model *model)
{
    plain_findings(model);
    structure_platform_findings(model);
}
