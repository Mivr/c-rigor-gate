#include "scopes.h"

#include <stdlib.h>

static const char modules_schema[] = "scopes-modules/1";
static const long long file_lines_ceiling = 10000000;

static bool is_test_kind(struct text kind)
{
    return text_is(kind, "c_test") || text_is(kind, "c_fuzz");
}

static bool package_of(struct text label, struct text *package)
{
    size_t end = 2;
    while (end < label.length && label.bytes[end] != ':') {
        end++;
    }
    package->bytes = label.bytes + 2;
    package->length = end - 2;
    return text_starts_with(label, text_of("//")) && end + 1 < label.length;
}

static bool is_text(const struct json_value *value)
{
    return value != NULL && value->kind == JSON_STRING;
}

static bool add_file(struct judge_context *context, struct text package, const struct json_value *file, struct scope_entries *files)
{
    const struct json_value *path = file->kind == JSON_OBJECT ? json_get_literal(file, "path") : NULL;
    const struct json_value *lines = file->kind == JSON_OBJECT ? json_get_literal(file, "code_lines") : NULL;
    if (!is_text(path) || lines == NULL || !json_is_integer(lines) || lines->integer < 0) {
        return scopes_refuse(context, "a file needs a path and its code_lines in the modules of ", package);
    }
    if (lines->integer > file_lines_ceiling) {
        return scopes_refuse(context, "a file has more than 10000000 code_lines in the modules of ", package);
    }
    struct scope_entry entry = {package, path->string, lines->integer};
    files->items[files->count++] = entry;
    return true;
}

static bool add_files(struct judge_context *context, struct text package, const struct json_value *list, struct scope_entries *files)
{
    bool good = true;
    for (size_t index = 0; good && index < list->count; index++) {
        good = add_file(context, package, list->items[index], files);
    }
    return good;
}

static bool deps_listed(struct judge_context *context, const struct json_value *target)
{
    const struct json_value *deps = json_get_literal(target, "deps");
    struct text label = json_get_literal(target, "label")->string;
    return deps == NULL || json_is_string_list(deps) || scopes_refuse(context, "the deps of a target are a list of labels: ", label);
}

static bool read_target(struct judge_context *context, const struct json_value *target, struct scope_entries *targets,
                        struct scope_entries *files)
{
    const struct json_value *label = target->kind == JSON_OBJECT ? json_get_literal(target, "label") : NULL;
    const struct json_value *kind = target->kind == JSON_OBJECT ? json_get_literal(target, "kind") : NULL;
    const struct json_value *list = target->kind == JSON_OBJECT ? json_get_literal(target, "files") : NULL;
    struct text package = {"", 0};
    if (!is_text(label) || !is_text(kind) || list == NULL || list->kind != JSON_ARRAY || !package_of(label->string, &package)) {
        return scopes_refuse(context, "a target needs a label //package:name, a kind and files", text_of(""));
    }
    if (is_test_kind(kind->string)) {
        return true;
    }
    struct scope_entry entry = {package, label->string, 0};
    targets->items[targets->count++] = entry;
    return add_files(context, package, list, files);
}

static size_t file_total(const struct json_value *targets)
{
    size_t total = 0;
    for (size_t index = 0; index < targets->count; index++) {
        const struct json_value *target = targets->items[index];
        const struct json_value *list = target->kind == JSON_OBJECT ? json_get_literal(target, "files") : NULL;
        total += list != NULL && list->kind == JSON_ARRAY ? list->count : 0;
    }
    return total;
}

static int entry_compare(const void *left, const void *right)
{
    const struct scope_entry *first = left;
    const struct scope_entry *second = right;
    int order = text_compare(first->package, second->package);
    return order != 0 ? order : text_compare(first->name, second->name);
}

static long long package_lines(const struct scope_entries *files, size_t *cursor, struct text package)
{
    long long lines = 0;
    while (*cursor < files->count && text_compare(files->items[*cursor].package, package) < 0) {
        (*cursor)++;
    }
    for (; *cursor < files->count && text_equal(files->items[*cursor].package, package); (*cursor)++) {
        bool repeated = *cursor > 0 && text_equal(files->items[*cursor - 1].package, package) &&
                        text_equal(files->items[*cursor - 1].name, files->items[*cursor].name);
        lines += repeated ? 0 : files->items[*cursor].lines;
    }
    return lines;
}

static void build_modules(struct arena *arena, const struct scope_entries *targets, const struct scope_entries *files,
                          struct scope_modules *modules)
{
    size_t cursor = 0;
    modules->items = arena_allocate(arena, (targets->count + 1) * sizeof *modules->items);
    modules->count = 0;
    for (size_t first = 0; first < targets->count;) {
        size_t last = first;
        while (last < targets->count && text_equal(targets->items[last].package, targets->items[first].package)) {
            last++;
        }
        struct scope_module module = {targets->items[first].package, &targets->items[first], last - first, 0, 0};
        module.code_lines = package_lines(files, &cursor, module.package);
        modules->items[modules->count++] = module;
        first = last;
    }
}

static bool read_targets(struct judge_context *context, const struct json_value *list, struct scope_entries *targets,
                         struct scope_entries *files)
{
    targets->items = arena_allocate(context->arena, (list->count + 1) * sizeof *targets->items);
    files->items = arena_allocate(context->arena, (file_total(list) + 1) * sizeof *files->items);
    targets->count = 0;
    files->count = 0;
    bool good = true;
    for (size_t index = 0; good && index < list->count; index++) {
        good = read_target(context, list->items[index], targets, files) && deps_listed(context, list->items[index]);
    }
    return good;
}

bool scopes_read_modules(struct judge_context *context, const struct json_value *document, struct scope_modules *modules)
{
    const struct json_value *schema = document->kind == JSON_OBJECT ? json_get_literal(document, "schema") : NULL;
    const struct json_value *list = document->kind == JSON_OBJECT ? json_get_literal(document, "targets") : NULL;
    struct scope_entries targets;
    struct scope_entries files;
    if (!json_is_string(schema, modules_schema) || list == NULL || list->kind != JSON_ARRAY) {
        return scopes_refuse(context, "the modules file needs the schema scopes-modules/1 and a targets list", text_of(""));
    }
    if (!read_targets(context, list, &targets, &files)) {
        return false;
    }
    qsort(targets.items, targets.count, sizeof *targets.items, entry_compare);
    qsort(files.items, files.count, sizeof *files.items, entry_compare);
    build_modules(context->arena, &targets, &files, modules);
    return true;
}
