#include "witness_bundle.h"

#include "buffer.h"
#include "pycheck.h"
#include "pyrepr.h"

static const char *const top_keys[] = {"product", "module"};
static const char *const module_keys[] = {"origin", "written_against"};

enum { TOP_KEY_COUNT = 2, MODULE_KEY_COUNT = 2 };

struct module_check {
    struct judge_context *context;
    const struct regex *label;
    const struct regex *sha;
    struct text name;
};

static bool module_problem(const struct module_check *check, const char *before, const char *after)
{
    struct buffer message;
    buffer_start(&message, check->context->arena);
    buffer_add_string(&message, "witness.toml: ");
    buffer_add_string(&message, before);
    buffer_add_text(&message, check->name);
    buffer_add_string(&message, after);
    return judge_internal_error(check->context, buffer_text(&message));
}

static bool non_empty(const struct module_check *check, const struct json_value *table, const char *key)
{
    const struct json_value *value = json_get_literal(table, key);
    if (value->kind == JSON_STRING && value->string.length > 0) {
        return true;
    }
    struct buffer after;
    buffer_start(&after, check->context->arena);
    buffer_add_byte(&after, ' ');
    buffer_add_string(&after, key);
    buffer_add_string(&after, " must be a non-empty string");
    return module_problem(check, "module ", after.bytes);
}

static bool bad_label(const struct module_check *check)
{
    struct buffer message;
    buffer_start(&message, check->context->arena);
    buffer_add_string(&message, "witness.toml: bad module label ");
    pyrepr_text(&message, check->name);
    return judge_internal_error(check->context, buffer_text(&message));
}

static bool check_module(const struct module_check *check, const struct json_value *table)
{
    struct name_list keys = {module_keys, MODULE_KEY_COUNT};
    if (!regex_fullmatch(check->label, check->name)) {
        return bad_label(check);
    }
    if (table->kind != JSON_OBJECT) {
        return module_problem(check, "module ", " must be a table");
    }
    if (!pycheck_exact_keys(table, keys)) {
        return module_problem(check, "module ", " must have exactly the keys origin, written_against");
    }
    if (!non_empty(check, table, "origin") || !non_empty(check, table, "written_against")) {
        return false;
    }
    if (!regex_fullmatch(check->sha, json_get_literal(table, "written_against")->string)) {
        return module_problem(check, "module ", " written_against must be 40 lowercase hex");
    }
    return true;
}

static bool check_modules(struct judge_context *context, const struct json_value *modules, struct witness_bundle *bundle)
{
    struct regex label;
    struct regex sha;
    struct module_check check = {context, &label, &sha, {"", 0}};
    if (!bundle_label_pattern(context->arena, &label) || !regex_compile(context->arena, "[0-9a-f]{40}", &sha)) {
        return judge_internal_error(context, text_of("witness bundle: patterns"));
    }
    struct text *labels = arena_allocate(context->arena, (modules->count + 1) * sizeof *labels);
    for (size_t i = 0; i < modules->count; i++) {
        check.name = modules->members[i].key;
        if (!check_module(&check, modules->members[i].value)) {
            return false;
        }
        labels[i] = check.name;
    }
    text_set_build(context->arena, labels, modules->count, &bundle->modules);
    return true;
}

static bool parse_manifest(struct judge_context *context, struct toml_input input, struct witness_bundle *bundle)
{
    struct json_value *document = NULL;
    struct name_list keys = {top_keys, TOP_KEY_COUNT};
    if (!bundle_parse_toml(context, "witness.toml", input, &document)) {
        return false;
    }
    if (!pycheck_exact_keys(document, keys)) {
        return judge_internal_error(context, text_of("witness.toml must have exactly the keys product and [module]"));
    }
    const struct json_value *product = json_get_literal(document, "product");
    if (product->kind != JSON_STRING || product->string.length == 0) {
        return judge_internal_error(context, text_of("witness.toml: product must be a non-empty string"));
    }
    bundle->product = product->string;
    const struct json_value *modules = json_get_literal(document, "module");
    if (modules->kind != JSON_OBJECT || modules->count == 0) {
        return judge_internal_error(context, text_of("witness.toml: [module] must list at least one module"));
    }
    return check_modules(context, modules, bundle);
}

static bool exact_entries(const struct bundle_reader *reader, const char *directory)
{
    struct directory_listing listing;
    if (!bundle_list(reader, directory, &listing)) {
        return false;
    }
    if (listing.count == 2 && text_is(listing.names[0], "files") && text_is(listing.names[1], "witness.toml")) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, reader->context->arena);
    buffer_add_string(&message, "witness bundle must hold exactly witness.toml and files/, found ");
    pycheck_texts(&message, listing.names, listing.count);
    return judge_internal_error(reader->context, buffer_text(&message));
}

static bool check_root(const struct bundle_reader *reader, const char *directory)
{
    enum bundle_kind kind = BUNDLE_SPECIAL;
    if (!bundle_kind_of(reader, directory, &kind)) {
        return false;
    }
    if (kind == BUNDLE_DIRECTORY) {
        return exact_entries(reader, directory);
    }
    struct buffer message;
    buffer_start(&message, reader->context->arena);
    buffer_add_string(&message, "witness bundle is not a directory (or is a symlink): ");
    buffer_add_string(&message, directory);
    return judge_internal_error(reader->context, buffer_text(&message));
}

static bool walk_files(const struct bundle_reader *reader, const char *directory, struct bundle_files *files)
{
    enum bundle_kind kind = BUNDLE_SPECIAL;
    if (!bundle_kind_of(reader, directory, &kind)) {
        return false;
    }
    return kind == BUNDLE_DIRECTORY ? bundle_walk(reader, directory, files)
                                    : bundle_fail(reader, "files is not a directory", text_of(""));
}

bool witness_bundle_load(struct judge_context *context, struct bundle_source source, struct witness_bundle *bundle)
{
    struct bundle_reader reader = {context, "witness bundle: ", "files/", true};
    struct toml_input input = {{"", 0}, source.extra_frames};
    if (!check_root(&reader, source.directory) ||
        !bundle_read_regular(&reader, directory_join(context->arena, source.directory, text_of("witness.toml")), &input.bytes) ||
        !parse_manifest(context, input, bundle)) {
        return false;
    }
    bundle->manifest = input.bytes;
    return walk_files(&reader, directory_join(context->arena, source.directory, text_of("files")), &bundle->files);
}
