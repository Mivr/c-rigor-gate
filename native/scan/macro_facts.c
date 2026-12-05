#include "macro_facts.h"

#include "macro_shape.h"
#include "pytext.h"

struct macro_walk {
    struct collector *collector;
    const struct macro_rules *rules;
    const struct product_macro *macros;
    size_t index;
    size_t *header_places;
    size_t *undefined_at;
    struct id_map defined;
};

static const struct product_macro *current_macro(const struct macro_walk *walk)
{
    return &walk->macros[walk->index];
}

static bool is_own_header(const struct gate_header *header, const struct product_macro *macro)
{
    return macro->gate || gate_header_is_at(header, macro->file->normal);
}

static bool is_foreign_guard(const struct macro_walk *walk, const struct product_macro *macro)
{
    const struct gate_header *header = gate_headers_find(walk->rules->gate_headers, macro->name);
    return header != NULL && !is_own_header(header, macro);
}

static void find_headers_read(struct macro_walk *walk)
{
    const struct gate_headers *headers = walk->rules->gate_headers;
    size_t count = walk->collector->macros.count;
    walk->header_places = arena_allocate(walk->collector->work.arena, (headers->headers.count + 1) * sizeof *walk->header_places);
    for (size_t i = 0; i < headers->headers.count; i++) {
        walk->header_places[i] = count;
    }
    for (size_t i = 0; i < count; i++) {
        const struct product_macro *macro = &walk->macros[i];
        const unsigned *header = id_map_value(&headers->by_guard, macro->name);
        if (header != NULL && !macro->undefines && !is_foreign_guard(walk, macro)) {
            walk->header_places[*header] = i;
        }
    }
}

static void find_undefinitions(struct macro_walk *walk)
{
    size_t count = walk->collector->macros.count;
    struct arena *arena = walk->collector->work.arena;
    struct id_map next = {{NULL, 0, 0}, NULL, 0};
    walk->undefined_at = arena_allocate(arena, (count + 1) * sizeof *walk->undefined_at);
    for (size_t i = count; i > 0; i--) {
        const struct product_macro *macro = &walk->macros[i - 1];
        unsigned *known = id_map_value(&next, macro->name);
        walk->undefined_at[i - 1] = known == NULL ? count : *known;
        if (macro->undefines && known != NULL) {
            *known = (unsigned)(i - 1);
        } else if (macro->undefines) {
            id_map_add(arena, &next, macro->name, (unsigned)(i - 1));
        }
    }
}

static bool uses_name(const struct macro_walk *walk, size_t header_index)
{
    const struct gate_header *headers = walk->rules->gate_headers->headers.items;
    const struct gate_header *header = &headers[header_index];
    size_t place = walk->header_places[header_index];
    unsigned name = current_macro(walk)->name;
    bool read = place < walk->collector->macros.count;
    return read && id_map_has(&header->names, name) && (walk->index < place || id_map_has(&header->late_names, name));
}

static bool is_shadowing(const struct macro_walk *walk)
{
    const struct product_macro *macro = current_macro(walk);
    const struct gate_header *headers = walk->rules->gate_headers->headers.items;
    if (id_map_has(&walk->collector->file_scope.found, macro->name)) {
        return true;
    }
    bool used = false;
    for (size_t i = 0; i < walk->rules->gate_headers->headers.count; i++) {
        if (!uses_name(walk, i)) {
            continue;
        }
        if (is_own_header(&headers[i], macro)) {
            return false;
        }
        used = true;
    }
    return used;
}

static bool has_reserved_prefix(const struct macro_walk *walk)
{
    const struct list *prefixes = walk->rules->prefixes;
    struct text spelling = names_spelling(walk->collector->names, current_macro(walk)->name);
    for (size_t i = 0; i < prefixes->count && !current_macro(walk)->gate; i++) {
        if (text_starts_with(spelling, list_text(prefixes, i))) {
            return true;
        }
    }
    return false;
}

static bool is_produced(const struct macro_walk *walk, const struct scanned_file *file)
{
    unsigned name = current_macro(walk)->name;
    const struct collector *inert = walk->rules->inert;
    const struct scanned_file *second = inert == NULL ? NULL : scanned_files_known(&inert->files, file->path_name);
    return second != NULL && id_map_has(&second->spelled, name) && !id_map_has(&file->spelled, name);
}

static bool renames_header(const struct macro_walk *walk, bool *renames)
{
    const struct product_macro *macro = current_macro(walk);
    const struct entered_header *entered = walk->collector->entered.items;
    unsigned name = names_add(walk->rules->entered->names, names_spelling(walk->collector->names, macro->name));
    *renames = false;
    for (size_t i = 0; i < walk->collector->entered.count && !macro->gate && !macro->undefines && !*renames; i++) {
        if (entered[i].macro_count <= walk->index || entered[i].macro_count > walk->undefined_at[walk->index]) {
            continue;
        }
        const struct id_map *spelled = entered_names_of(walk->rules->entered, entered[i].file);
        if (spelled == NULL) {
            return false;
        }
        *renames = id_map_has(spelled, name) || is_produced(walk, entered[i].file);
    }
    return true;
}

static bool is_flagged(const struct macro_walk *walk, bool *flagged)
{
    const struct product_macro *macro = current_macro(walk);
    const struct collector *collector = walk->collector;
    bool reserved = macro->name == NAME_NONE || names_is(collector->names, macro->name, NAME_RESERVED) ||
                    id_map_has(&collector->toolchain_macros, macro->name);
    *flagged = reserved || (macro->name == NAME_GUARD_CALL && !macro->gate) || is_foreign_guard(walk, macro) ||
               is_shadowing(walk) || has_reserved_prefix(walk);
    return *flagged || renames_header(walk, flagged);
}

static const char *unflagged_prefix(const struct macro_walk *walk)
{
    const struct product_macro *macro = current_macro(walk);
    if (macro->gate) {
        return NULL;
    }
    if (macro->undefines) {
        return id_map_has(&walk->defined, macro->name) ? "#undef-product " : NULL;
    }
    return macro_shape_is_allowed(walk->collector->names, macro->rest) ? NULL : "#macro-shape ";
}

static void add_macro_fact(struct macro_walk *walk, const char *prefix, struct list *found)
{
    const struct product_macro *macro = current_macro(walk);
    struct text spelling = macro->name == NAME_NONE ? text_of("?") : names_spelling(walk->collector->names, macro->name);
    struct text name = text_concat(walk->collector->work.arena, text_of(prefix), spelling);
    fact_add(walk->collector->work.arena, found, name, macro->place);
}

static bool read_macro(struct macro_walk *walk, struct list *found)
{
    const struct product_macro *macro = current_macro(walk);
    bool flagged = false;
    if (!is_flagged(walk, &flagged)) {
        return false;
    }
    const char *prefix = !flagged ? unflagged_prefix(walk) : macro->undefines ? "#undef " : "#define ";
    if (prefix != NULL) {
        add_macro_fact(walk, prefix, found);
    }
    if (!macro->undefines && macro->name != NAME_NONE) {
        id_map_add(walk->collector->work.arena, &walk->defined, macro->name, 0);
    }
    return true;
}

bool macro_facts(struct collector *collector, const struct macro_rules *rules, struct list *found)
{
    struct macro_walk walk = {.collector = collector, .rules = rules, .macros = collector->macros.items};
    find_headers_read(&walk);
    find_undefinitions(&walk);
    while (walk.index < collector->macros.count) {
        if (!read_macro(&walk, found)) {
            return false;
        }
        walk.index++;
    }
    return true;
}
