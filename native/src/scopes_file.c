#include "scopes.h"

#include "buffer.h"

static const char *const kind_names[] = {"library", "driver", "host_core", "subsystem", "generic", "system"};
static const char *const list_names[] = {"data", "host_only", "sim_only"};
static const char *const cap_names[] = {"system_subsystems", "subsystem_modules", "module_code_lines", "driver_code_lines",
                                        "host_core_code_lines"};
static const long long cap_ceilings[] = {5, 20, 2000, 1000, 2500};
static const char *const top_keys[] = {"application", "caps", "kinds", "library", "driver", "host_core", "subsystem", "generic", "system"};
static const char *const application_keys[] = {"name"};
static const char *const scope_keys[] = {"name", "paths", "system"};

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

const char *scopes_list_name(enum scope_list_kind kind)
{
    return list_names[kind];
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

static bool only_keys(struct judge_context *context, const struct json_value *table, const char *const *keys, size_t count)
{
    for (size_t index = 0; index < table->count; index++) {
        if (!is_known(table->members[index].key, keys, count)) {
            return scopes_refuse(context, "unknown key ", table->members[index].key);
        }
    }
    return true;
}

static bool read_application(struct judge_context *context, const struct json_value *document, struct scope_file *file)
{
    const struct json_value *application = json_get_literal(document, "application");
    if (application == NULL || application->kind != JSON_OBJECT) {
        return scopes_refuse(context, "the file needs an [application] table", text_of(""));
    }
    const struct json_value *name = json_get_literal(application, "name");
    if (name == NULL || name->kind != JSON_STRING || name->string.length == 0) {
        return scopes_refuse(context, "[application] needs a name", text_of(""));
    }
    file->application = name->string;
    return only_keys(context, application, application_keys, 1);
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
    bool good = only_keys(context, caps, cap_names, SCOPE_CAP_COUNT);
    for (size_t index = 0; good && index < SCOPE_CAP_COUNT; index++) {
        good = read_cap(context, caps, index, file);
    }
    return good;
}

static bool compile_patterns(struct judge_context *context, const struct json_value *list, struct scope_list *patterns)
{
    patterns->patterns = arena_allocate(context->arena, (list->count + 1) * sizeof *patterns->patterns);
    patterns->count = list->count;
    bool good = true;
    for (size_t index = 0; good && index < list->count; index++) {
        good = glob_compile(context->arena, list->items[index]->string, &patterns->patterns[index], context->failure);
    }
    return good;
}

static bool read_paths(struct judge_context *context, const struct json_value *table, struct scope *scope)
{
    const struct json_value *paths = json_get_literal(table, "paths");
    struct scope_list compiled = {NULL, 0};
    if (paths == NULL || !json_is_string_list(paths) || paths->count == 0) {
        return scopes_refuse(context, "paths must be a non-empty list of patterns in ", scope->name);
    }
    bool good = compile_patterns(context, paths, &compiled);
    scope->paths = compiled.patterns;
    scope->path_count = compiled.count;
    return good;
}

static bool read_list(struct judge_context *context, const struct json_value *kinds, enum scope_list_kind kind, struct scope_file *file)
{
    const struct json_value *list = json_get_literal(kinds, list_names[kind]);
    struct json_value *empty = json_new(context->arena, JSON_ARRAY);
    if (list != NULL && !json_is_string_list(list)) {
        return scopes_refuse(context, "[kinds] lists patterns of packages: ", text_of(list_names[kind]));
    }
    return compile_patterns(context, list != NULL ? list : empty, &file->lists[kind]);
}

static bool read_kinds(struct judge_context *context, const struct json_value *document, struct scope_file *file)
{
    const struct json_value *kinds = json_get_literal(document, "kinds");
    struct json_value *empty = json_new(context->arena, JSON_OBJECT);
    if (kinds != NULL && kinds->kind != JSON_OBJECT) {
        return scopes_refuse(context, "[kinds] must be a table", text_of(""));
    }
    kinds = kinds != NULL ? kinds : empty;
    bool good = only_keys(context, kinds, list_names, SCOPE_LIST_COUNT);
    for (size_t index = 0; good && index < SCOPE_LIST_COUNT; index++) {
        good = read_list(context, kinds, (enum scope_list_kind)index, file);
    }
    return good;
}

static bool read_system_name(struct judge_context *context, const struct json_value *table, struct scope *scope)
{
    const struct json_value *system = json_get_literal(table, "system");
    scope->system = text_of("");
    if (scope->kind != SCOPE_SUBSYSTEM) {
        return true;
    }
    if (system == NULL || system->kind != JSON_STRING) {
        return scopes_refuse(context, "a subsystem names its system: ", scope->name);
    }
    scope->system = system->string;
    return true;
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
    size_t key_count = kind == SCOPE_SUBSYSTEM ? 3 : 2;
    return only_keys(context, table, scope_keys, key_count) && read_system_name(context, table, scope) &&
           read_paths(context, table, scope);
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

static bool link_systems(struct judge_context *context, struct scope_file *file)
{
    for (size_t index = 0; index < file->count; index++) {
        struct scope *scope = &file->scopes[index];
        scope->system_index = scopes_find(file, scope->system, SCOPE_SYSTEM);
        if (scope->kind == SCOPE_SUBSYSTEM && scope->system_index == file->count) {
            return scopes_refuse(context, "a subsystem names an unknown system: ", scope->name);
        }
        if (scopes_find(file, scope->name, scope->kind) != index) {
            return scopes_refuse(context, "two tables of one kind have the name ", scope->name);
        }
    }
    return true;
}

bool scopes_read_file(struct judge_context *context, const struct json_value *document, struct scope_file *file)
{
    if (document->kind != JSON_OBJECT) {
        return scopes_refuse(context, "the file must be a table", text_of(""));
    }
    file->scopes = arena_allocate(context->arena, (table_count(document) + 1) * sizeof *file->scopes);
    file->count = 0;
    bool good = only_keys(context, document, top_keys, sizeof top_keys / sizeof top_keys[0]) &&
                read_application(context, document, file) && read_caps(context, document, file) && read_kinds(context, document, file);
    for (size_t kind = 0; good && kind < SCOPE_KIND_COUNT; kind++) {
        good = read_kind(context, document, (enum scope_kind)kind, file);
    }
    return good && link_systems(context, file);
}
