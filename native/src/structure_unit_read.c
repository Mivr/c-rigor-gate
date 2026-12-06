#include "structure_data.h"

#include "buffer.h"

static const char *const file_keys[] = {"path", "lines", "bytes", "longest_line"};
static const char *const unit_keys[] = {"src", "files", "functions", "refs"};
static const char *const unit_optional_keys[] = {"conversions", "pointer_casts", "int_casts", "unions", "names",
                                                 "declared_types", "gate_files", "catalogs", "catalog_casts"};

static bool parse_file(const struct facts_reader *reader, const struct json_value *entry, struct structure_file *file)
{
    struct name_list keys = {file_keys, 4};
    return structure_exact(reader, entry, keys, "file") &&
           structure_text(reader, json_get_literal(entry, "path"), "file path", &file->path) &&
           facts_natural(reader, json_get_literal(entry, "lines"), "lines", &file->lines) &&
           facts_natural(reader, json_get_literal(entry, "bytes"), "bytes", &file->bytes) &&
           facts_natural(reader, json_get_literal(entry, "longest_line"), "longest_line", &file->longest_line);
}

static bool distinct_paths(struct arena *arena, const struct structure_unit *unit)
{
    struct text *paths = arena_allocate(arena, (unit->file_count + 1) * sizeof *paths);
    for (size_t i = 0; i < unit->file_count; i++) {
        paths[i] = unit->files[i].path;
    }
    struct text_set set;
    return text_set_build(arena, paths, unit->file_count, &set);
}

static bool parse_files(const struct facts_reader *reader, const struct json_value *files, struct structure_unit *unit)
{
    unit->file_count = 0;
    if (!structure_list(reader, files, "files")) {
        return false;
    }
    unit->files = arena_allocate(reader->arena, (files->count + 1) * sizeof *unit->files);
    for (size_t i = 0; i < files->count; i++) {
        if (!parse_file(reader, files->items[i], &unit->files[i])) {
            return false;
        }
        unit->file_count++;
    }
    return distinct_paths(reader->arena, unit) || facts_fail(reader, "a file listed twice in a unit");
}

static bool lists_source(const struct structure_unit *unit)
{
    for (size_t i = 0; i < unit->file_count; i++) {
        if (text_equal(unit->files[i].path, unit->src)) {
            return true;
        }
    }
    return false;
}

static bool unit_source(const struct facts_reader *reader, const struct json_value *entry, struct structure_unit *unit)
{
    if (!structure_text(reader, json_get_literal(entry, "src"), "unit src", &unit->src)) {
        return false;
    }
    unit->generated = json_get_literal(entry, "generated") != NULL && json_get_literal(entry, "generated")->kind == JSON_TRUE;
    if (unit->generated || lists_source(unit)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "unit ");
    buffer_add_text(&message, unit->src);
    buffer_add_string(&message, " does not list its own source among its files");
    return facts_fail_text(reader, buffer_text(&message));
}

static bool parse_functions(const struct facts_reader *reader, const struct json_value *functions, struct structure_unit *unit)
{
    unit->function_count = 0;
    if (!structure_list(reader, functions, "functions")) {
        return false;
    }
    unit->functions = arena_allocate(reader->arena, (functions->count + 1) * sizeof *unit->functions);
    for (size_t i = 0; i < functions->count; i++) {
        if (!structure_parse_function(reader, functions->items[i], &unit->functions[i])) {
            return false;
        }
        unit->function_count++;
    }
    return true;
}

static bool gate_files(const struct facts_reader *reader, const struct json_value *value, struct structure_unit *unit)
{
    unit->gate_file_count = 0;
    if (value == NULL || value->kind == JSON_NULL) {
        return true;
    }
    if (!structure_list(reader, value, "gate_files")) {
        return false;
    }
    unit->gate_files = arena_allocate(reader->arena, (value->count + 1) * sizeof *unit->gate_files);
    for (size_t i = 0; i < value->count; i++) {
        if (!structure_text(reader, value->items[i], "gate file", &unit->gate_files[i])) {
            return false;
        }
        unit->gate_file_count++;
    }
    return true;
}

static bool event_facts(const struct facts_reader *reader, const struct json_value *entry, struct structure_unit *unit)
{
    return structure_records(reader, json_get_literal(entry, "catalogs"), "catalogs", &unit->catalogs) &&
           structure_records(reader, json_get_literal(entry, "catalog_casts"), "catalog_casts", &unit->catalog_casts) &&
           structure_records(reader, json_get_literal(entry, "contract_uses"), "contract_uses", &unit->contract_uses) &&
           structure_records(reader, json_get_literal(entry, "linked"), "linked", &unit->linked);
}

static bool unit_facts(const struct facts_reader *reader, const struct json_value *entry, struct structure_unit *unit)
{
    return structure_conversions(reader, json_get_literal(entry, "conversions"), &unit->conversions) &&
           structure_records(reader, json_get_literal(entry, "pointer_casts"), "pointer_casts", &unit->pointer_casts) &&
           structure_records(reader, json_get_literal(entry, "unions"), "unions", &unit->unions) &&
           structure_records(reader, json_get_literal(entry, "names"), "names", &unit->names) &&
           structure_records(reader, json_get_literal(entry, "declared_types"), "declared_types", &unit->declared_types) &&
           gate_files(reader, json_get_literal(entry, "gate_files"), unit) &&
           structure_records(reader, json_get_literal(entry, "int_casts"), "int_casts", &unit->int_casts) && event_facts(reader, entry, unit);
}

static bool is_newer_key(struct text key)
{
    return text_is(key, "contract_uses") || text_is(key, "linked") || text_is(key, "generated");
}

static const struct json_value *without_newer(struct arena *arena, const struct json_value *entry)
{
    if (entry->kind != JSON_OBJECT) {
        return entry;
    }
    struct json_value *kept = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < entry->count; i++) {
        if (!is_newer_key(entry->members[i].key)) {
            json_put(arena, kept, entry->members[i].key, entry->members[i].value);
        }
    }
    return kept;
}

bool structure_parse_unit(const struct facts_reader *reader, const struct json_value *entry, struct structure_unit *unit)
{
    struct key_spec spec = {{unit_keys, 4}, {unit_optional_keys, 9}, "unit"};
    return structure_optional(reader, without_newer(reader->arena, entry), &spec) && parse_files(reader, json_get_literal(entry, "files"), unit) &&
           unit_source(reader, entry, unit) && parse_functions(reader, json_get_literal(entry, "functions"), unit) &&
           structure_sites(reader, json_get_literal(entry, "refs"), true, &unit->refs) && unit_facts(reader, entry, unit);
}
