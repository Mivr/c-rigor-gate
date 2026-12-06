#include "collector.h"

#include "collector_marker.h"
#include "file_io.h"
#include "pytext.h"

#include <string.h>

void collector_open(struct collector *collector, struct work work, struct names *names, const struct file_rules *rules)
{
    memset(collector, 0, sizeof *collector);
    collector->work = work;
    collector->names = names;
    collector->files.work = work;
    collector->files.names = names;
    collector->files.rules = rules;
    collector->attributes.names = names;
    collector->toolchain.names = names;
    file_scope_names_open(&collector->file_scope, names);
    collector->guards.names = names;
    collector->stores.names = names;
    collector->escapes.names = names;
    collector->extensions.names = names;
    collector->extensions.arena = work.arena;
    collector->extensions.facts = &collector->identifiers;
    collector->extensions.gate_facts = &collector->gate_identifiers;
}

static void note_declared(struct collector *collector, unsigned name, bool vendor)
{
    bool opens = name == NAME_OPEN_PARENTHESIS && collector->toolchain.depth == 0;
    if (!vendor && opens && names_is_declarable(collector->names, collector->previous_system)) {
        id_map_add(collector->work.arena, &collector->declared, collector->previous_system, 0);
    }
    collector->previous_system = name;
}

static void scan_system_line(struct collector *collector, struct text line, struct scanned_file *file)
{
    struct token_reader reader;
    struct token token;
    tokens_open(&reader, collector->names, line);
    while (tokens_next(&reader, &token)) {
        toolchain_code_feed(&collector->toolchain, token, collector->place);
        file_scope_names_feed(&collector->file_scope, token);
        note_declared(collector, token.name, file->vendor);
        if (token.kind == TOKEN_IDENTIFIER) {
            id_map_add(collector->work.arena, &file->spelled, token.name, 0);
        }
    }
}

static void note_fact(struct collector *collector, struct list *facts, unsigned name)
{
    fact_add(collector->work.arena, facts, names_spelling(collector->names, name), collector->place);
}

static void note_use(struct collector *collector, struct list *uses, unsigned name)
{
    struct name_use *use = list_add(collector->work.arena, uses, sizeof *use);
    use->name = name;
    use->file = collector->current->index;
    use->line = collector->place.line;
}

static void note_identifier(struct collector *collector, unsigned name, bool gate)
{
    struct list *identifiers = gate ? &collector->gate_identifiers : &collector->identifiers;
    note_use(collector, &collector->uses, name);
    if (names_is(collector->names, name, NAME_WATCHED | NAME_EXTENSION)) {
        note_fact(collector, identifiers, name);
    }
    if (name == NAME_STATIC && collector->previous == NAME_OPEN_BRACKET) {
        note_fact(collector, identifiers, NAME_STATIC_BRACKET);
    }
}

static void note_call(struct collector *collector, struct token token)
{
    if (token.name == NAME_OPEN_PARENTHESIS && collector->pending_call != NAME_NONE) {
        note_fact(collector, &collector->calls, collector->pending_call);
    }
    bool callable = token.kind == TOKEN_IDENTIFIER && !names_is(collector->names, token.name, NAME_KEYWORD | NAME_NOT_A_CALL);
    collector->pending_call = callable ? token.name : NAME_NONE;
}

static void scan_product_token(struct collector *collector, struct token token, bool gate)
{
    extension_tracker_feed(&collector->extensions, token, gate, &collector->place);
    if (attribute_tracker_feed(&collector->attributes, token)) {
        note_fact(collector, &collector->attribute_facts, token.name);
    }
    if (token.kind == TOKEN_IDENTIFIER) {
        note_identifier(collector, token.name, gate);
    }
    bool opens = token.name == NAME_OPEN_PARENTHESIS && !gate;
    if (opens && names_is_declarable(collector->names, collector->previous)) {
        note_use(collector, &collector->call_sites, collector->previous);
    }
    collector->previous = token.name;
    if (!gate) {
        guard_tracker_feed(&collector->guards, token, collector->place);
        store_tracker_feed(&collector->stores, token, collector->place);
        escape_tracker_feed(&collector->escapes, token, collector->place);
    }
    collector->brace_depth += (token.name == NAME_OPEN_BRACE) - (token.name == NAME_CLOSE_BRACE);
    note_call(collector, token);
}

static void scan_product_line(struct collector *collector, struct text line, bool gate)
{
    struct token_reader reader;
    struct token token;
    tokens_open(&reader, collector->names, line);
    while (tokens_next(&reader, &token)) {
        scan_product_token(collector, token, gate);
    }
}

static void note_definition(struct collector *collector, const struct definition *definition)
{
    unsigned name = definition->name.length == 0 ? NAME_NONE : names_add(collector->names, definition->name);
    if (collector->current->system) {
        id_map_add(collector->work.arena, &collector->toolchain_macros, name, 0);
        return;
    }
    struct product_macro *macro = list_add(collector->work.arena, &collector->macros, sizeof *macro);
    macro->undefines = definition->undefines;
    macro->gate = collector->current->gate;
    macro->name = name;
    macro->place = collector->place;
    macro->rest = definition->rest;
    macro->file = collector->current;
}

static void scan_text_line(struct collector *collector, struct text line)
{
    struct definition definition;
    struct text pragma;
    if (directive_definition(line, &definition)) {
        note_definition(collector, &definition);
        return;
    }
    bool is_pragma = directive_pragma(line, &pragma);
    if (!is_pragma && collector->current->system) {
        scan_system_line(collector, line, collector->current);
    } else if (!is_pragma) {
        scan_product_line(collector, line, collector->current->gate);
    } else if (!collector->current->system) {
        fact_add(collector->work.arena, &collector->pragmas, pytext_strip(pragma), collector->place);
    }
}

static bool scan_line(struct collector *collector, struct text line)
{
    struct line_marker marker;
    collector->number++;
    if (directive_marker(line, &marker)) {
        return collector_read_marker(collector, &marker);
    }
    struct scanned_file *before_markers = collector->current;
    if (before_markers == NULL) {
        collector->current = scanned_files_find(&collector->files, text_of("<unknown>"));
    }
    if (!collector->current->system) {
        toolchain_code_leave(&collector->toolchain);
    }
    if (!scanned_files_show(&collector->files, collector->current)) {
        return false;
    }
    collector->place.file = collector->current->shown;
    collector->place.line = collector->number;
    scan_text_line(collector, line);
    collector->current = before_markers;
    return true;
}

bool collector_scan(struct collector *collector, struct text text)
{
    size_t start = 0;
    while (start <= text.length) {
        size_t end = text_find(text, text_of("\n"), start);
        if (!scan_line(collector, text_slice(text, start, end))) {
            return false;
        }
        start = end + 1;
    }
    toolchain_code_leave(&collector->toolchain);
    guard_tracker_finish(&collector->guards);
    return true;
}

bool collector_scan_file(struct collector *collector, const char *path)
{
    struct text bytes;
    return file_read(collector->work.arena, path, &bytes, collector->work.failure) &&
           collector_scan(collector, pytext_decode(collector->work.arena, bytes));
}
