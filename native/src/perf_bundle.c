#include "perf_bundle.h"

#include "buffer.h"
#include "grade_policy.h"
#include "pycheck.h"
#include "pyint.h"
#include "pyrepr.h"
#include "regex.h"
#include "repo_path.h"

#include <string.h>

static const char *const top_keys[] = {"version", "product", "target"};
static const char *const target_keys[] = {"id", "module", "srcs", "sizes", "seed", "class"};

enum { TOP_KEY_COUNT = 3, TARGET_KEY_COUNT = 6 };

struct target_where {
    struct judge_context *context;
    struct text where;
    const struct regex *label;
    const struct regex *ident;
};

static bool manifest_problem(struct judge_context *context, struct text first, const char *second, struct text third)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "perf.toml: ");
    buffer_add_text(&message, first);
    buffer_add_string(&message, second);
    buffer_add_text(&message, third);
    return judge_internal_error(context, buffer_text(&message));
}

static bool where_problem(const struct target_where *where, const char *why)
{
    return manifest_problem(where->context, where->where, why, text_of(""));
}

bool bundle_label_pattern(struct arena *arena, struct regex *label)
{
    return regex_compile(arena, "//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", label);
}

bool bundle_parse_toml(struct judge_context *context, const char *name, struct toml_input input, struct json_value **document)
{
    struct toml_wrap wrap = {name, " is not valid UTF-8 TOML: ", true};
    return grade_policy_toml(context, &wrap, input, document);
}

static bool string_value(const struct target_where *where, const struct json_value *value, const char *what, struct text *text)
{
    if (value->kind != JSON_STRING || value->string.length == 0) {
        return manifest_problem(where->context, where->where, what, text_of(" must be a non-empty string"));
    }
    *text = value->string;
    return true;
}

static bool src_problem(const struct target_where *where, struct text src, const char *reason)
{
    struct buffer detail;
    buffer_start(&detail, where->context->arena);
    pyrepr_text(&detail, src);
    buffer_add_string(&detail, ": ");
    buffer_add_string(&detail, reason);
    return manifest_problem(where->context, where->where, " src ", buffer_text(&detail));
}

static bool safe_srcs(const struct target_where *where, const struct text *items, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        const char *reason = repo_path_unsafe_reason(items[i]);
        if (reason != NULL) {
            return src_problem(where, items[i], reason);
        }
        if (text_is(items[i], "perf.toml")) {
            return where_problem(where, " src may not be perf.toml");
        }
    }
    return true;
}

static bool check_srcs(const struct target_where *where, const struct json_value *srcs, struct perf_bundle_target *target)
{
    bool valid = srcs->kind == JSON_ARRAY && srcs->count > 0;
    struct text *items = arena_allocate(where->context->arena, ((valid ? srcs->count : 0) + 1) * sizeof *items);
    for (size_t i = 0; valid && i < srcs->count; i++) {
        valid = srcs->items[i]->kind == JSON_STRING;
        items[i] = srcs->items[i]->string;
    }
    if (!valid) {
        return where_problem(where, " srcs must be a non-empty list of strings");
    }
    if (!text_set_build(where->context->arena, items, srcs->count, &target->srcs)) {
        return where_problem(where, " srcs has duplicates");
    }
    return safe_srcs(where, items, srcs->count);
}

static bool sizes_multiple(struct arena *arena, const struct json_value *first, const struct json_value *second)
{
    if (json_integer_compare(first, json_integer(arena, 1)) < 0 || !json_is_natural(second)) {
        return false;
    }
    struct text small = pyint_digits(arena, first);
    struct text large = pyint_digits(arena, second);
    return pyint_compare(large, pyint_add(arena, small, small)) >= 0 && pyint_divides(arena, small, large);
}

static bool check_sizes(const struct target_where *where, const struct json_value *sizes)
{
    if (sizes->kind != JSON_ARRAY || sizes->count != 2) {
        return where_problem(where, " sizes must be exactly two integers");
    }
    for (size_t i = 0; i < 2; i++) {
        if (!json_is_integer(sizes->items[i])) {
            return where_problem(where, " sizes must be an integer");
        }
    }
    if (sizes_multiple(where->context->arena, sizes->items[0], sizes->items[1])) {
        return true;
    }
    struct buffer detail;
    buffer_start(&detail, where->context->arena);
    pystr_value(&detail, sizes);
    return manifest_problem(where->context, where->where, " sizes must be [n, k*n] with n >= 1 and k >= 2, got ", buffer_text(&detail));
}

static bool check_ident(struct target_where *where, const struct json_value *table, struct perf_bundle_target *target)
{
    struct buffer detail;
    if (!string_value(where, json_get_literal(table, "id"), " id", &target->ident)) {
        return false;
    }
    if (!regex_fullmatch(where->ident, target->ident)) {
        buffer_start(&detail, where->context->arena);
        pyrepr_text(&detail, target->ident);
        buffer_add_string(&detail, " must match [a-z0-9-]+");
        return manifest_problem(where->context, where->where, " id ", buffer_text(&detail));
    }
    buffer_start(&detail, where->context->arena);
    buffer_add_string(&detail, "target ");
    buffer_add_text(&detail, target->ident);
    where->where = buffer_text(&detail);
    return true;
}

static bool check_module(const struct target_where *where, const struct json_value *table, struct perf_bundle_target *target)
{
    if (!string_value(where, json_get_literal(table, "module"), " module", &target->module)) {
        return false;
    }
    if (regex_fullmatch(where->label, target->module)) {
        return true;
    }
    struct buffer detail;
    buffer_start(&detail, where->context->arena);
    pyrepr_text(&detail, target->module);
    buffer_add_string(&detail, " is not //pkg:name");
    return manifest_problem(where->context, where->where, " module ", buffer_text(&detail));
}

static bool check_seed_and_class(const struct target_where *where, const struct json_value *table, struct perf_bundle_target *target)
{
    target->seed = json_get_literal(table, "seed");
    if (!json_is_integer(target->seed)) {
        return where_problem(where, " seed must be an integer");
    }
    if (!pyint_is_unsigned_word(target->seed)) {
        return where_problem(where, " seed must be in [0, 2^64)");
    }
    const struct json_value *cost = json_get_literal(table, "class");
    if (!json_is_string(cost, "linear") && !json_is_string(cost, "nlogn")) {
        return where_problem(where, " class must be one of linear, nlogn");
    }
    target->cost_class = cost->string;
    return true;
}

static bool check_target(struct target_where *where, const struct json_value *table, struct perf_bundle_target *target)
{
    struct name_list keys = {target_keys, TARGET_KEY_COUNT};
    if (table->kind != JSON_OBJECT) {
        return where_problem(where, " must be a table");
    }
    if (!pycheck_exact_keys(table, keys)) {
        return where_problem(where, " must have exactly the keys class, id, module, seed, sizes, srcs");
    }
    if (!check_ident(where, table, target) || !check_module(where, table, target) || !check_seed_and_class(where, table, target)) {
        return false;
    }
    target->sizes = json_get_literal(table, "sizes");
    return check_srcs(where, json_get_literal(table, "srcs"), target) && check_sizes(where, target->sizes);
}

static bool check_top(struct judge_context *context, const struct json_value *document, struct perf_bundle *bundle)
{
    struct name_list keys = {top_keys, TOP_KEY_COUNT};
    struct target_where top = {context, {"", 0}, NULL, NULL};
    if (!pycheck_exact_keys(document, keys)) {
        return judge_internal_error(context, text_of("perf.toml must have exactly the keys version, product and [[target]]"));
    }
    const struct json_value *version = json_get_literal(document, "version");
    if (!json_is_integer(version)) {
        return where_problem(&top, "version must be an integer");
    }
    if (!json_number_equals(version, 1)) {
        return where_problem(&top, "version must be 1");
    }
    if (!string_value(&top, json_get_literal(document, "product"), "product", &bundle->product)) {
        return false;
    }
    const struct json_value *tables = json_get_literal(document, "target");
    if (tables->kind != JSON_ARRAY || tables->count == 0) {
        return where_problem(&top, "[[target]] must list at least one target");
    }
    return true;
}

static bool unique_ids(struct judge_context *context, const struct perf_bundle *bundle)
{
    struct text *ids = arena_allocate(context->arena, (bundle->count + 1) * sizeof *ids);
    for (size_t i = 0; i < bundle->count; i++) {
        ids[i] = bundle->targets[i].ident;
    }
    struct text_set unique;
    return text_set_build(context->arena, ids, bundle->count, &unique) ||
           judge_internal_error(context, text_of("perf.toml: duplicate target ids"));
}

static bool parse_targets(struct judge_context *context, const struct json_value *tables, struct perf_bundle *bundle)
{
    struct regex label;
    struct regex ident;
    if (!bundle_label_pattern(context->arena, &label) || !regex_compile(context->arena, "[a-z0-9-]+", &ident)) {
        return judge_internal_error(context, text_of("perf bundle: patterns"));
    }
    bundle->targets = arena_allocate(context->arena, (tables->count + 1) * sizeof *bundle->targets);
    bundle->count = tables->count;
    for (size_t i = 0; i < tables->count; i++) {
        struct buffer where;
        buffer_start(&where, context->arena);
        buffer_add_string(&where, "target ");
        buffer_add_unsigned(&where, i + 1);
        struct target_where place = {context, buffer_text(&where), &label, &ident};
        if (!check_target(&place, tables->items[i], &bundle->targets[i])) {
            return false;
        }
    }
    return unique_ids(context, bundle);
}

static bool parse_manifest(struct judge_context *context, struct toml_input input, struct perf_bundle *bundle)
{
    struct json_value *document = NULL;
    return bundle_parse_toml(context, "perf.toml", input, &document) && check_top(context, document, bundle) &&
           parse_targets(context, json_get_literal(document, "target"), bundle);
}

static struct text_set named_sources(struct arena *arena, const struct perf_bundle *bundle)
{
    size_t total = 0;
    for (size_t i = 0; i < bundle->count; i++) {
        total += bundle->targets[i].srcs.count;
    }
    struct text *names = arena_allocate(arena, (total + 1) * sizeof *names);
    size_t count = 0;
    for (size_t i = 0; i < bundle->count; i++) {
        for (size_t j = 0; j < bundle->targets[i].srcs.count; j++) {
            names[count++] = bundle->targets[i].srcs.items[j];
        }
    }
    struct text_set named;
    text_set_build(arena, names, count, &named);
    return named;
}

static bool listed_problem(const struct bundle_reader *reader, const char *what, struct text_set names)
{
    if (names.count == 0) {
        return true;
    }
    struct buffer detail;
    buffer_start(&detail, reader->context->arena);
    for (size_t i = 0; i < names.count; i++) {
        buffer_add_string(&detail, i > 0 ? ", " : "");
        buffer_add_text(&detail, names.items[i]);
    }
    return bundle_fail(reader, what, buffer_text(&detail));
}

static bool match_files(const struct bundle_reader *reader, struct perf_bundle *bundle)
{
    struct arena *arena = reader->context->arena;
    struct text *found = arena_allocate(arena, (bundle->files.count + 1) * sizeof *found);
    size_t kept = 0;
    for (size_t i = 0; i < bundle->files.count; i++) {
        if (!text_is(bundle->files.items[i].path, "perf.toml")) {
            bundle->files.items[kept] = bundle->files.items[i];
            found[kept++] = bundle->files.items[i].path;
        }
    }
    bundle->files.count = kept;
    struct text_set present = {found, kept};
    struct text_set named = named_sources(arena, bundle);
    return listed_problem(reader, "perf.toml names missing files: ", text_set_minus(arena, &named, &present)) &&
           listed_problem(reader, "files that perf.toml does not name: ", text_set_minus(arena, &present, &named));
}

bool perf_bundle_load(struct judge_context *context, struct bundle_source source, struct perf_bundle *bundle)
{
    struct bundle_reader reader = {context, "perf bundle: ", "", false};
    enum bundle_kind kind = BUNDLE_SPECIAL;
    if (!bundle_kind_of(&reader, source.directory, &kind)) {
        return false;
    }
    if (kind != BUNDLE_DIRECTORY) {
        return bundle_fail(&reader, "not a directory (or is a symlink): ", text_of(source.directory));
    }
    if (!bundle_walk(&reader, source.directory, &bundle->files)) {
        return false;
    }
    const struct bundle_file *manifest = bundle_find(&bundle->files, text_of("perf.toml"));
    if (manifest == NULL) {
        return bundle_fail(&reader, "missing perf.toml", text_of(""));
    }
    struct toml_input input = {manifest->data, source.extra_frames};
    bundle->manifest = manifest->data;
    return parse_manifest(context, input, bundle) && match_files(&reader, bundle);
}
