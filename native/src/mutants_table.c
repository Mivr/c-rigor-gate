#include "mutants_table.h"

#include "buffer.h"
#include "file_io.h"
#include "grade_policy.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "regex.h"

#include <stdlib.h>

static const char *const top_keys[] = {"module"};
static const char *const module_keys[] = {"perf"};
static const char *const class_keys[] = {"class"};
static const char *const classes[] = {"O(1)", "O(log n)", "O(n)", "O(n log n)"};

struct table_reader {
    struct judge_context *context;
    struct regex label;
};

static bool refuse_module(const struct table_reader *reader, struct text module, const char *why)
{
    struct buffer message;
    buffer_start(&message, reader->context->arena);
    buffer_add_string(&message, "policy: module ");
    pyrepr_text(&message, module);
    buffer_add_string(&message, why);
    return judge_internal_error(reader->context, buffer_text(&message));
}

static bool refuse_target(const struct table_reader *reader, struct text module, struct text target)
{
    struct buffer why;
    buffer_start(&why, reader->context->arena);
    buffer_add_string(&why, " perf ");
    pyrepr_text(&why, target);
    buffer_add_string(&why, " needs exactly class = one of O(1), O(log n), O(n), O(n log n)");
    buffer_add_byte(&why, '\0');
    return refuse_module(reader, module, why.bytes);
}

static bool read_target(const struct table_reader *reader, const struct json_member *member, struct perf_class *target)
{
    const struct json_value *entry = member->value;
    struct name_list keys = {class_keys, 1};
    struct name_list known = {classes, sizeof classes / sizeof classes[0]};
    const struct json_value *cost = entry->kind == JSON_OBJECT ? json_get_literal(entry, "class") : NULL;
    if (!regex_fullmatch(&reader->label, member->key) || cost == NULL || !pycheck_exact_keys(entry, keys) ||
        cost->kind != JSON_STRING || !pycheck_name_in(cost->string, known)) {
        return false;
    }
    *target = (struct perf_class){member->key, cost->string};
    return true;
}

static bool read_classes(const struct table_reader *reader, const struct json_value *table, struct planned_module *module)
{
    const struct json_value *perf = json_get_literal(table, "perf");
    size_t count = perf == NULL || perf->kind != JSON_OBJECT ? 0 : perf->count;
    if (perf != NULL && perf->kind != JSON_OBJECT) {
        return refuse_module(reader, module->label, ": perf must be a table of tables");
    }
    module->perf = arena_allocate(reader->context->arena, (count + 1) * sizeof *module->perf);
    for (module->perf_count = 0; module->perf_count < count; module->perf_count++) {
        const struct json_member *member = &perf->members[module->perf_count];
        if (!read_target(reader, member, &module->perf[module->perf_count])) {
            return refuse_target(reader, module->label, member->key);
        }
    }
    return true;
}

static bool read_module(const struct table_reader *reader, const struct json_member *member, struct planned_module *module)
{
    const struct json_value *table = member->value;
    struct name_list known = {module_keys, 1};
    bool plain = regex_fullmatch(&reader->label, member->key) && pycheck_only_keys(table, known);
    *module = (struct planned_module){member->key, member->key, NULL, 0, {NULL, 0}, {NULL, 0}};
    return plain ? read_classes(reader, table, module) : refuse_module(reader, member->key, " may only carry perf");
}

static int compare_labels(const void *left, const void *right)
{
    return text_compare(((const struct planned_module *)left)->label, ((const struct planned_module *)right)->label);
}

static bool read_document(struct judge_context *context, const char *path, struct json_value **document)
{
    struct toml_input input = {{"", 0}, 0};
    struct toml_wrap wrap = {path, " is not valid TOML: ", false};
    return file_read(context->arena, path, &input.bytes, context->failure) && grade_policy_toml(context, &wrap, input, document);
}

bool mutants_table_read(struct judge_context *context, const char *path, struct planned_modules *modules)
{
    struct table_reader reader = {context, {NULL, 0, NULL, NULL}};
    struct json_value *document = NULL;
    struct name_list keys = {top_keys, 1};
    if (!read_document(context, path, &document) || !regex_compile(context->arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &reader.label)) {
        return false;
    }
    const struct json_value *tables = json_get_literal(document, "module");
    if (!pycheck_exact_keys(document, keys) || tables->kind != JSON_OBJECT) {
        return judge_internal_error(context, text_of("policy: the only top-level table is [module.\"label\"]"));
    }
    modules->items = arena_allocate(context->arena, (tables->count + 1) * sizeof *modules->items);
    for (modules->count = 0; modules->count < tables->count; modules->count++) {
        if (!read_module(&reader, &tables->members[modules->count], &modules->items[modules->count])) {
            return false;
        }
    }
    qsort(modules->items, modules->count, sizeof *modules->items, compare_labels);
    return true;
}

struct text_set mutants_table_packages(struct arena *arena, const struct planned_modules *modules)
{
    struct text *packages = arena_allocate(arena, (modules->count + 1) * sizeof *packages);
    struct text_set set;
    size_t count = 0;
    for (size_t i = 0; i < modules->count; i++) {
        struct text package = mutants_plan_package(modules->items[i].label);
        if (text_starts_with(package, text_of("//"))) {
            packages[count++] = (struct text){package.bytes + 2, package.length - 2};
        }
    }
    text_set_build(arena, packages, count, &set);
    return set;
}
