#include "unit_structure.h"

#include "declarations.h"
#include "defined_catalogs.h"
#include "layout_text.h"
#include "paths.h"
#include "text_set.h"
#include "unit_checks.h"

static struct json_value *file_fact(struct arena *arena, const struct unit_file *file)
{
    struct json_value *fact = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, fact, "path", json_string(arena, file->shown));
    json_put_literal(arena, fact, "lines", json_integer(arena, (long long)file->source.line_count));
    json_put_literal(arena, fact, "bytes", json_integer(arena, (long long)file->source.data.length));
    json_put_literal(arena, fact, "longest_line", json_integer(arena, (long long)file->source.longest_line));
    return fact;
}

static struct json_value *file_facts(struct unit_files *files, const struct text_set *paths)
{
    struct arena *arena = files->work.arena;
    struct fact_rows facts = {arena, {NULL, 0, 0}};
    for (size_t i = paths->count; i > 0; i--) {
        struct unit_file *file = unit_files_find(files, paths->items[i - 1]);
        struct row_key key;
        if (file->system) {
            continue;
        }
        row_key_start(&key, arena);
        row_key_text(&key, unit_files_show(files, file));
        row_key_order_ends(&key);
        fact_rows_add(&facts, &key, file_fact(arena, file));
    }
    return fact_rows_unique_json(&facts);
}

static struct json_value *gate_file_names(struct unit_files *files, const struct text_set *paths)
{
    struct arena *arena = files->work.arena;
    struct list names = {NULL, 0, 0};
    struct text_set shown;
    for (size_t i = 0; i < paths->count; i++) {
        struct unit_file *file = unit_files_find(files, paths->items[i]);
        if (!file->compiler && file->gate) {
            list_add_text(arena, &names, unit_files_show(files, file));
        }
    }
    text_set_build(arena, names.items, names.count, &shown);
    struct json_value *array = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < shown.count; i++) {
        json_append(arena, array, json_string(arena, shown.items[i]));
    }
    return array;
}

static struct text_set located_names(struct unit_files *files, struct text main_path, bool *main_located)
{
    struct list names = {NULL, 0, 0};
    struct text_set set;
    for (size_t i = 0; i < files->files.count; i++) {
        const struct unit_file *file = unit_files_at(files, i);
        struct text normal = file->located ? layout_normpath(files->work.arena, file->path) : text_of("");
        *main_located = *main_located || text_equal(normal, main_path);
        if (file->located && !file->system) {
            list_add_text(files->work.arena, &names, normal);
        }
    }
    text_set_build(files->work.arena, names.items, names.count, &set);
    return set;
}

static bool read_dump(struct unit_scan *scan, const struct json_value *document)
{
    scan->ast.files = scan->files;
    if (!ast_read(&scan->ast, document)) {
        return false;
    }
    function_keys_open(&scan->keys, scan->files, scan->ast.root);
    c_types_open(&scan->types, scan->files, scan->ast.root);
    return !scan->work.failure->raised;
}

static void put_names(struct unit_scan *scan, const struct text_set *paths, struct json_value *facts)
{
    struct arena *arena = scan->work.arena;
    json_put_literal(arena, facts, "files", file_facts(scan->files, paths));
    json_put_literal(arena, facts, "names", declared_names(scan->files, scan->ast.root));
    json_put_literal(arena, facts, "declared_types", declared_types(scan->files, scan->ast.root));
    json_put_literal(arena, facts, "linked", declared_links(scan));
    json_put_literal(arena, facts, "gate_files", gate_file_names(scan->files, paths));
    struct catalog_facts catalogs = defined_catalogs(scan);
    if (catalogs.catalogs->count > 0) {
        json_put_literal(arena, facts, "catalogs", catalogs.catalogs);
    }
    if (catalogs.casts->count > 0) {
        json_put_literal(arena, facts, "catalog_casts", catalogs.casts);
    }
}

static struct text_set read_names(struct arena *arena, struct text main_path, const struct list *included)
{
    struct list names = {NULL, 0, 0};
    struct text_set read;
    list_add_text(arena, &names, main_path);
    for (size_t i = 0; i < included->count; i++) {
        list_add_text(arena, &names, list_text(included, i));
    }
    text_set_build(arena, names.items, names.count, &read);
    return read;
}

static bool finish_unit(struct unit_scan *scan, const struct included_text *included, struct json_value *facts)
{
    struct arena *arena = scan->work.arena;
    struct text main_path = layout_normpath(arena, included->source_path);
    struct text_set read = read_names(arena, main_path, &included->names);
    bool main_located = false;
    struct text_set located = located_names(scan->files, main_path, &main_located);
    struct text_set new_names = text_set_minus(arena, &located, &read);
    struct text_set every = text_set_join(arena, &located, &read);
    if ((!main_located && !check_wrapper(scan->files, included)) || !check_read_files(scan->files, &new_names)) {
        return false;
    }
    struct text shown = unit_files_show(scan->files, unit_files_find(scan->files, included->source_path));
    json_put_literal(arena, facts, "src", json_string(arena, shown));
    put_names(scan, &every, facts);
    return !scan->work.failure->raised;
}

bool unit_structure(struct unit_scan *scan, const struct unit_request *request, struct json_value **facts)
{
    struct arena *arena = scan->work.arena;
    struct included_text included = {request->source_path, include_names(scan->files, request->include_text)};
    struct text_set read = read_names(arena, layout_normpath(arena, request->source_path), &included.names);
    *facts = json_new(arena, JSON_OBJECT);
    return check_read_files(scan->files, &read) && read_dump(scan, request->document) && scan_functions(scan, *facts) &&
           (request->contract.contract->count == 0 || contract_uses_put(scan, &request->contract, *facts)) && finish_unit(scan, &included, *facts);
}
