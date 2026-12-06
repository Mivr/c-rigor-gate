#include "scopes.h"

#include "buffer.h"

#include <string.h>

static const char *const kind_names[] = {"library", "driver", "host_core", "subsystem", "system_part", "generic_module", "system"};
static const char *const cap_names[] = {"system_subsystems", "subsystem_modules", "module_code_lines", "driver_code_lines",
                                        "host_core_code_lines", "system_part_modules"};
static const long long cap_ceilings[] = {5, 20, 2000, 1000, 2500, 5};
static const char *const top_keys[] = {"application", "caps", "kinds", "library", "driver", "host_core", "subsystem", "system_part",
                                       "generic_module", "system"};
static const char *const application_keys[] = {"name", "binary"};
static const char *const system_keys[] = {"name", "paths", "system"};
static const char *const core_keys[] = {"name", "paths", "application"};
static const char *const generic_keys[] = {"name", "paths", "catalog"};

bool scopes_refuse(struct judge_context *context, const char *before, struct text what)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "scopes: ");
    buffer_add_string(&message, before);
    buffer_add_text(&message, what);
    return judge_internal_error(context, buffer_text(&message));
}

const char *scopes_kind_name(enum scope_kind kind)
{
    return kind_names[kind];
}

size_t scopes_find(const struct scope_file *file, struct text name, enum scope_kind kind)
{
    size_t index = 0;
    while (index < file->count && !(file->scopes[index].kind == kind && text_equal(file->scopes[index].name, name))) {
        index++;
    }
    return index;
}

static bool is_known(struct text key, const char *const *keys, size_t count)
{
    bool known = false;
    for (size_t index = 0; index < count; index++) {
        known = known || text_is(key, keys[index]);
    }
    return known;
}

bool scopes_only_keys(struct judge_context *context, const struct json_value *table, const char *const *keys, size_t count)
{
    for (size_t index = 0; index < table->count; index++) {
        if (!is_known(table->members[index].key, keys, count)) {
            return scopes_refuse(context, "unknown key ", table->members[index].key);
        }
    }
    return true;
}

static bool read_binary(struct judge_context *context, const struct json_value *application, struct scope_file *file, struct text name)
{
    const struct json_value *binary = json_get_literal(application, "binary");
    bool label = binary != NULL && binary->kind == JSON_STRING && text_starts_with(binary->string, text_of("//")) &&
                 memchr(binary->string.bytes, ':', binary->string.length) != NULL;
    if (!label) {
        return scopes_refuse(context, "an application names its c_binary as binary = \"//package:name\": ", name);
    }
    for (size_t index = 0; index < file->application_count; index++) {
        if (text_equal(file->binaries[index], binary->string)) {
            return scopes_refuse(context, "two applications name the binary ", binary->string);
        }
    }
    file->binaries[file->application_count] = binary->string;
    return true;
}

static bool read_one_application(struct judge_context *context, const struct json_value *application, struct scope_file *file)
{
    const struct json_value *name = application->kind == JSON_OBJECT ? json_get_literal(application, "name") : NULL;
    if (name == NULL || name->kind != JSON_STRING || name->string.length == 0) {
        return scopes_refuse(context, "every [[application]] needs a name", text_of(""));
    }
    for (size_t index = 0; index < file->application_count; index++) {
        if (text_equal(file->applications[index], name->string)) {
            return scopes_refuse(context, "two applications have the name ", name->string);
        }
    }
    if (!scopes_only_keys(context, application, application_keys, 2) || !read_binary(context, application, file, name->string)) {
        return false;
    }
    file->applications[file->application_count++] = name->string;
    return true;
}

static bool read_application(struct judge_context *context, const struct json_value *document, struct scope_file *file)
{
    const struct json_value *application = json_get_literal(document, "application");
    bool listed = application != NULL && application->kind == JSON_ARRAY && application->count > 0;
    if (application == NULL || (application->kind != JSON_OBJECT && !listed)) {
        return scopes_refuse(context, "the file needs an [application] table or [[application]] tables", text_of(""));
    }
    size_t count = listed ? application->count : 1;
    file->applications = arena_allocate(context->arena, count * sizeof *file->applications);
    file->binaries = arena_allocate(context->arena, count * sizeof *file->binaries);
    file->application_count = 0;
    bool good = true;
    for (size_t index = 0; good && index < count; index++) {
        good = read_one_application(context, listed ? application->items[index] : application, file);
    }
    return good;
}

static bool read_cap(struct judge_context *context, const struct json_value *caps, size_t index, struct scope_file *file)
{
    const struct json_value *value = json_get_literal(caps, cap_names[index]);
    file->caps[index] = cap_ceilings[index];
    if (value == NULL) {
        return true;
    }
    if (!json_is_integer(value) || value->integer < 1 || value->integer > cap_ceilings[index]) {
        return scopes_refuse(context, "a cap is a whole number that may only lower the gate's: ", text_of(cap_names[index]));
    }
    file->caps[index] = value->integer;
    return true;
}

static bool read_caps(struct judge_context *context, const struct json_value *document, struct scope_file *file)
{
    const struct json_value *caps = json_get_literal(document, "caps");
    struct json_value *empty = json_new(context->arena, JSON_OBJECT);
    if (caps != NULL && caps->kind != JSON_OBJECT) {
        return scopes_refuse(context, "[caps] must be a table", text_of(""));
    }
    caps = caps != NULL ? caps : empty;
    bool good = scopes_only_keys(context, caps, cap_names, SCOPE_CAP_COUNT);
    for (size_t index = 0; good && index < SCOPE_CAP_COUNT; index++) {
        good = read_cap(context, caps, index, file);
    }
    return good;
}

static bool read_paths(struct judge_context *context, const struct json_value *table, struct scope *scope)
{
    const struct json_value *paths = json_get_literal(table, "paths");
    if (paths == NULL || !json_is_string_list(paths) || paths->count == 0) {
        return scopes_refuse(context, "paths must be a non-empty list of patterns in ", scope->name);
    }
    scope->paths = arena_allocate(context->arena, paths->count * sizeof *scope->paths);
    scope->patterns = arena_allocate(context->arena, paths->count * sizeof *scope->patterns);
    scope->path_count = paths->count;
    bool good = true;
    for (size_t index = 0; good && index < paths->count; index++) {
        scope->patterns[index] = paths->items[index]->string;
        good = glob_compile(context->arena, paths->items[index]->string, &scope->paths[index], context->failure);
    }
    return good;
}

bool scopes_has_system(enum scope_kind kind)
{
    return kind == SCOPE_SUBSYSTEM || kind == SCOPE_SYSTEM_PART;
}

static bool read_named(struct judge_context *context, const struct json_value *table, const char *key, struct text *name)
{
    const struct json_value *value = json_get_literal(table, key);
    *name = text_of("");
    if (value != NULL && (value->kind != JSON_STRING || value->string.length == 0)) {
        return scopes_refuse(context, "a name of a table is a non-empty string: ", text_of(key));
    }
    *name = value != NULL ? value->string : *name;
    return true;
}

static bool read_links(struct judge_context *context, const struct json_value *table, struct scope *scope)
{
    if (!read_named(context, table, "system", &scope->system) || !read_named(context, table, "application", &scope->application)) {
        return false;
    }
    if (scopes_has_system(scope->kind) && scope->system.length == 0) {
        return scopes_refuse(context, "a subsystem or system part names its system: ", scope->name);
    }
    return true;
}

static const char *const *keys_of(enum scope_kind kind, size_t *count)
{
    *count = kind == SCOPE_HOST_CORE || kind == SCOPE_GENERIC_MODULE || scopes_has_system(kind) ? 3 : 2;
    return kind == SCOPE_HOST_CORE ? core_keys : kind == SCOPE_GENERIC_MODULE ? generic_keys : system_keys;
}

static bool read_scope(struct judge_context *context, const struct json_value *table, enum scope_kind kind, struct scope *scope)
{
    if (table->kind != JSON_OBJECT) {
        return scopes_refuse(context, "every entry must be a table: ", text_of(kind_names[kind]));
    }
    const struct json_value *name = json_get_literal(table, "name");
    if (name == NULL || name->kind != JSON_STRING || name->string.length == 0) {
        return scopes_refuse(context, "every table needs a name: ", text_of(kind_names[kind]));
    }
    scope->name = name->string;
    scope->kind = kind;
    size_t key_count = 0;
    const char *const *keys = keys_of(kind, &key_count);
    return scopes_only_keys(context, table, keys, key_count) && read_links(context, table, scope) && read_paths(context, table, scope) &&
           (kind != SCOPE_GENERIC_MODULE || scopes_read_catalog(context, table, scope));
}

static size_t table_count(const struct json_value *document)
{
    size_t count = 0;
    for (size_t kind = 0; kind < SCOPE_KIND_COUNT; kind++) {
        const struct json_value *tables = json_get_literal(document, kind_names[kind]);
        count += tables != NULL && tables->kind == JSON_ARRAY ? tables->count : 0;
    }
    return count;
}

static bool read_kind(struct judge_context *context, const struct json_value *document, enum scope_kind kind, struct scope_file *file)
{
    const struct json_value *tables = json_get_literal(document, kind_names[kind]);
    if (tables == NULL) {
        return true;
    }
    if (tables->kind != JSON_ARRAY) {
        return scopes_refuse(context, "must be an array of tables: ", text_of(kind_names[kind]));
    }
    bool good = true;
    for (size_t index = 0; good && index < tables->count; index++) {
        good = read_scope(context, tables->items[index], kind, &file->scopes[file->count++]);
    }
    return good;
}

static size_t application_of(const struct scope_file *file, struct text name)
{
    size_t index = 0;
    while (index < file->application_count && !text_equal(file->applications[index], name)) {
        index++;
    }
    return index;
}

static bool link_application(struct judge_context *context, const struct scope_file *file, struct scope *scope)
{
    bool single = file->application_count == 1 && scope->application.length == 0;
    scope->application_index = single ? 0 : application_of(file, scope->application);
    if (scope->kind != SCOPE_HOST_CORE || scope->application_index < file->application_count) {
        return true;
    }
    if (scope->application.length == 0) {
        return scopes_refuse(context, "with several applications a host_core table names its application: ", scope->name);
    }
    return scopes_refuse(context, "a host_core table names an unknown application: ", scope->name);
}

static bool link_scopes(struct judge_context *context, struct scope_file *file)
{
    for (size_t index = 0; index < file->count; index++) {
        struct scope *scope = &file->scopes[index];
        scope->system_index = scopes_find(file, scope->system, SCOPE_SYSTEM);
        if (scopes_has_system(scope->kind) && scope->system_index == file->count) {
            return scopes_refuse(context, "a subsystem or system part names an unknown system: ", scope->name);
        }
        if (scopes_find(file, scope->name, scope->kind) != index) {
            return scopes_refuse(context, "two tables of one kind have the name ", scope->name);
        }
        if (!link_application(context, file, scope)) {
            return false;
        }
    }
    return true;
}

static const char *const part_directories[] = {"system", "foreign", "shared"};

enum { PART_DIRECTORY_COUNT = sizeof part_directories / sizeof part_directories[0] };

static struct text system_root(struct text pattern)
{
    struct text root = pattern;
    if (text_ends_with(root, text_of("/**"))) {
        root.length -= 3;
    }
    return root;
}

static bool is_part_path(struct arena *arena, struct text path, struct text root, size_t directory)
{
    struct buffer exact;
    buffer_start(&exact, arena);
    buffer_add_text(&exact, root);
    buffer_add_byte(&exact, '/');
    buffer_add_string(&exact, part_directories[directory]);
    struct text below = buffer_wrapped(arena, "", buffer_text(&exact), "/**");
    return text_equal(path, buffer_text(&exact)) || text_equal(path, below);
}

static size_t part_directory_of(struct arena *arena, const struct scope *part, const struct scope *system)
{
    for (size_t pattern = 0; part->path_count == 1 && pattern < system->path_count; pattern++) {
        for (size_t directory = 0; directory < PART_DIRECTORY_COUNT; directory++) {
            if (is_part_path(arena, part->patterns[0], system_root(system->patterns[pattern]), directory)) {
                return directory;
            }
        }
    }
    return PART_DIRECTORY_COUNT;
}

static bool check_part(struct judge_context *context, struct scope_file *file, size_t index)
{
    struct scope *part = &file->scopes[index];
    part->part_directory = part_directory_of(context->arena, part, &file->scopes[part->system_index]);
    if (part->part_directory == PART_DIRECTORY_COUNT) {
        return scopes_refuse(context, "a system part has one path, system/, foreign/ or shared/ directly under its system: ", part->name);
    }
    for (size_t earlier = 0; earlier < index; earlier++) {
        const struct scope *other = &file->scopes[earlier];
        bool same = other->kind == SCOPE_SYSTEM_PART && other->system_index == part->system_index &&
                    other->part_directory == part->part_directory;
        if (same) {
            return scopes_refuse(context, "a system has one system part of each directory: ", part->name);
        }
    }
    return true;
}

static bool check_parts(struct judge_context *context, struct scope_file *file)
{
    bool good = true;
    for (size_t index = 0; good && index < file->count; index++) {
        good = file->scopes[index].kind != SCOPE_SYSTEM_PART || check_part(context, file, index);
    }
    return good;
}

bool scopes_read_file(
struct judge_context *context, const struct json_value *document, struct scope_file *file)
{
    if (document->kind != JSON_OBJECT) {
        return scopes_refuse(context, "the file must be a table", text_of(""));
    }
    file->scopes = arena_allocate(context->arena, (table_count(document) + 1) * sizeof *file->scopes);
    file->count = 0;
    bool good = scopes_only_keys(context, document, top_keys, sizeof top_keys / sizeof top_keys[0]) &&
                read_application(context, document, file) && read_caps(context, document, file) && scopes_read_lists(context, document, file);
    for (size_t kind = 0; good && kind < SCOPE_KIND_COUNT; kind++) {
        good = read_kind(context, document, (enum scope_kind)kind, file);
    }
    return good && link_scopes(context, file) && check_parts(context, file);
}
