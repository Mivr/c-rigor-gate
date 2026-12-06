#include "reserved_macros.h"

#include "collector_marker.h"
#include "directives.h"
#include "fact_rows.h"
#include "lexer.h"
#include "pytext.h"
#include "scanned_files.h"
#include "text_set.h"
#include "tokens.h"

struct macro_allowance {
    const char *name;
    bool prefix;
    const char *const *origins;
};

static const char *const unistd_origins[] = {"unistd.h", "bits/confname.h", NULL};
static const char *const sysconf_origins[] = {"unistd.h", "bits/confname.h", "bits/sysconf.h", NULL};
static const char *const predef_origins[] = {"stdc-predef.h", NULL};
static const char *const stdio_origins[] = {"stdio.h", NULL};
static const char *const complex_origins[] = {"complex.h", NULL};
static const char *const stdbool_origins[] = {"stdbool.h", NULL};
static const char *const stdalign_origins[] = {"stdalign.h", NULL};
static const struct macro_allowance allowances[] = {
    {"_POSIX_C_SOURCE", false, NULL},
    {"_XOPEN_SOURCE", false, NULL},
    {"_GNU_SOURCE", false, NULL},
    {"_DEFAULT_SOURCE", false, NULL},
    {"_SC_", true, sysconf_origins},
    {"_PC_", true, unistd_origins},
    {"_CS_", true, unistd_origins},
    {"_POSIX_", true, unistd_origins},
    {"__STDC_", true, predef_origins},
    {"_IOFBF", false, stdio_origins},
    {"_IOLBF", false, stdio_origins},
    {"_IONBF", false, stdio_origins},
    {"_Complex_I", false, complex_origins},
    {"_Imaginary_I", false, complex_origins},
    {"__bool_true_false_are_defined", false, stdbool_origins},
    {"__alignas_is_defined", false, stdalign_origins},
    {"__alignof_is_defined", false, stdalign_origins},
};

struct macro_scan {
    struct unit_files *files;
    struct list product;
    struct list flagged;
    struct fact_rows uses;
    struct unit_file *current;
};

static bool reserved_name(struct text name)
{
    char second = name.length > 1 ? name.bytes[1] : '\0';
    return name.length > 1 && name.bytes[0] == '_' && (second == '_' || (second >= 'A' && second <= 'Z'));
}

static bool product_file(const struct unit_file *file)
{
    return !file->compiler && !file->system && !file->gate;
}

static struct text below_triple(struct text relative)
{
    size_t slash = text_find(relative, text_of("/"), 0);
    struct text first = text_slice(relative, 0, slash < relative.length ? slash : relative.length);
    bool triple = slash < relative.length && text_find(first, text_of("-"), 0) < first.length;
    return triple ? text_from(relative, slash + 1) : relative;
}

static bool listed_origin(const char *const *origins, struct text relative)
{
    for (size_t i = 0; origins[i] != NULL; i++) {
        if (text_is(relative, origins[i])) {
            return true;
        }
    }
    return false;
}

static bool from_origin(struct unit_files *files, const struct unit_file *file, const char *const *origins)
{
    struct text relative = text_of("");
    if (!path_below_deepest_root(files->work.arena, files->rules, file->path, &relative)) {
        return false;
    }
    return listed_origin(origins, relative) || listed_origin(origins, below_triple(relative));
}

static bool allowed(struct unit_files *files, struct text name, const struct unit_file *file)
{
    for (size_t i = 0; i < sizeof allowances / sizeof allowances[0]; i++) {
        const struct macro_allowance *entry = &allowances[i];
        bool named = entry->prefix ? text_starts_with(name, text_of(entry->name)) : text_is(name, entry->name);
        if (named) {
            return entry->origins == NULL || from_origin(files, file, entry->origins);
        }
    }
    return false;
}

static void note_line(struct macro_scan *scan, struct text line)
{
    struct line_marker marker;
    struct definition definition;
    struct arena *arena = scan->files->work.arena;
    if (directive_marker(line, &marker)) {
        scan->current = unit_files_find(scan->files, marker_file_name(arena, &marker));
        return;
    }
    bool defines = directive_definition(line, &definition) && !definition.undefines;
    if (defines && scan->current != NULL && !scan->current->compiler && !product_file(scan->current) &&
        reserved_name(definition.name) && !allowed(scan->files, definition.name, scan->current)) {
        list_add_text(arena, &scan->flagged, definition.name);
    }
}

static void read_defines(struct macro_scan *scan, struct text defines)
{
    size_t start = 0;
    while (start < defines.length) {
        size_t end = text_find(defines, text_of("\n"), start);
        end = end < defines.length ? end : defines.length;
        note_line(scan, text_slice(defines, start, end));
        start = end + 1;
    }
}

static struct text defined_name(struct text line)
{
    struct definition definition;
    return directive_definition(line, &definition) ? definition.name : text_of("");
}

static void add_use(struct fact_rows *rows, struct text file, long long line, struct text name)
{
    struct row_key key;
    struct json_value *fact = json_new(rows->arena, JSON_OBJECT);
    json_put_literal(rows->arena, fact, "file", json_string(rows->arena, file));
    json_put_literal(rows->arena, fact, "line", line_json(rows->arena, line));
    json_put_literal(rows->arena, fact, "name", json_string(rows->arena, name));
    row_key_start(&key, rows->arena);
    row_key_text(&key, file);
    row_key_line(&key, line);
    row_key_text(&key, name);
    row_key_order_ends(&key);
    fact_rows_add(rows, &key, fact);
}

static void scan_line(struct macro_scan *scan, const struct text_set *flagged, struct text shown, const struct logical_line *line)
{
    struct token_reader reader;
    struct token token;
    struct text skipped = defined_name(line->text);
    tokens_open(&reader, scan->files->names, line->text);
    while (tokens_next(&reader, &token)) {
        struct text name = names_spelling(scan->files->names, token.name);
        if (token.kind == TOKEN_IDENTIFIER && !text_equal(name, skipped) && text_set_has(flagged, name)) {
            add_use(&scan->uses, shown, (long long)line->line, name);
        }
    }
}

static bool scan_file(struct macro_scan *scan, const struct text_set *flagged, struct unit_file *file)
{
    struct list lines = {NULL, 0, 0};
    struct text shown = unit_files_show(scan->files, file);
    if (!logical_lines(scan->files->work, file->source.data, &lines)) {
        return false;
    }
    for (size_t i = 0; i < lines.count; i++) {
        scan_line(scan, flagged, shown, (const struct logical_line *)lines.items + i);
    }
    return true;
}

static void note_products(struct macro_scan *scan)
{
    for (size_t i = 0; i < scan->files->files.count; i++) {
        struct unit_file *file = unit_files_at(scan->files, i);
        if (file->is_read && product_file(file)) {
            struct unit_file **slot = list_add(scan->files->work.arena, &scan->product, sizeof *slot);
            *slot = file;
        }
    }
}

bool reserved_macro_uses(struct unit_files *files, struct text defines, struct json_value *facts)
{
    struct arena *arena = files->work.arena;
    struct macro_scan scan = {files, {NULL, 0, 0}, {NULL, 0, 0}, {arena, {NULL, 0, 0}}, NULL};
    struct text_set flagged;
    note_products(&scan);
    read_defines(&scan, defines);
    text_set_build(arena, scan.flagged.items, scan.flagged.count, &flagged);
    for (size_t i = 0; flagged.count > 0 && i < scan.product.count; i++) {
        if (!scan_file(&scan, &flagged, ((struct unit_file **)scan.product.items)[i])) {
            return false;
        }
    }
    if (scan.uses.rows.count > 0) {
        json_put_literal(arena, facts, "reserved_macro_uses", fact_rows_unique_json(&scan.uses));
    }
    return !files->work.failure->raised;
}
