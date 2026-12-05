#include "packages.h"

#include "directory.h"
#include "files.h"
#include "json_write.h"
#include "sha256.h"
#include "tree_daemon.h"
#include "tree_files.h"

static const char build_file[] = "BUCK";

bool packages_write_file(const struct package_files *package, const char *name, struct text data)
{
    const struct grading *grading = package->grading;
    struct buffer root;
    buffer_start(&root, grading->arena);
    buffer_add_string(&root, tree_path(grading, package->tree, "grade"));
    buffer_add_byte(&root, '/');
    buffer_add_text(&root, grading->options.cell);
    buffer_add_byte(&root, '/');
    buffer_add_string(&root, package->name);
    const struct tree_writer writer = {grading, buffer_text(&root).bytes, json_new(grading->arena, JSON_OBJECT)};
    const struct tree_file file = {text_of(name), data, false};
    return tree_write(&writer, &file);
}

static bool require_free(const struct package_files *package)
{
    const struct grading *grading = package->grading;
    const char *product = directory_join(grading->arena, grading_path(grading, package->tree), grading->options.cell);
    bool taken = path_lexists(directory_join(grading->arena, product, text_of(package->name)));
    return !taken || grading_refuse(grading, "the product has a directory with the name of a package the gate generates: ", text_of(package->name));
}

static void add_attribute(struct buffer *out, const char *name, struct text value)
{
    buffer_add_string(out, "    ");
    buffer_add_string(out, name);
    buffer_add_string(out, " = \"");
    buffer_add_text(out, value);
    buffer_add_string(out, "\",\n");
}

static void add_quoted(struct buffer *out, struct text value, bool first)
{
    buffer_add_string(out, first ? "\"" : ", \"");
    buffer_add_text(out, value);
    buffer_add_byte(out, '"');
}

static void add_numbers(struct buffer *out, const struct json_value *sizes)
{
    buffer_add_string(out, "    sizes = [");
    for (size_t i = 0; i < sizes->count; i++) {
        buffer_add_string(out, i > 0 ? ", " : "");
        json_add_integer(out, sizes->items[i]);
    }
    buffer_add_string(out, "],\n");
}

static void add_perf_sources(struct buffer *out, const struct perf_target *target)
{
    const struct json_value *declared = target->bundled == NULL ? json_get_literal(target->declared, "srcs") : NULL;
    const struct json_member *sorted = declared == NULL ? NULL : json_sorted_members(out->arena, declared);
    size_t count = declared == NULL ? target->bundled->srcs.count : declared->count;
    buffer_add_string(out, "    srcs = [");
    for (size_t i = 0; i < count; i++) {
        add_quoted(out, declared == NULL ? target->bundled->srcs.items[i] : sorted[i].key, i == 0);
    }
    buffer_add_string(out, "],\n");
}

static void add_perf_deps(struct buffer *out, const struct perf_target *target)
{
    const struct json_value *deps = target->bundled == NULL ? json_get_literal(target->declared, "deps") : NULL;
    if (deps == NULL || deps->count == 0) {
        return;
    }
    buffer_add_string(out, "    deps = [");
    for (size_t i = 0; i < deps->count; i++) {
        add_quoted(out, deps->items[i]->string, i == 0);
    }
    buffer_add_string(out, "],\n");
}

static void add_perf_call(struct buffer *out, const struct perf_target *target)
{
    buffer_add_string(out, "\nc_perf(\n");
    add_attribute(out, "name", target->name);
    add_attribute(out, "module", target->module);
    add_perf_sources(out, target);
    add_perf_deps(out, target);
    add_numbers(out, target->bundled != NULL ? target->bundled->sizes : json_get_literal(target->declared, "sizes"));
    buffer_add_string(out, "    seed = ");
    json_add_integer(out, target->bundled != NULL ? target->bundled->seed : json_get_literal(target->declared, "seed"));
    buffer_add_string(out, ",\n)\n");
}

static bool add_source(const struct grading *grading, struct json_value *files, struct text path, struct text data)
{
    const struct json_value *known = json_get(files, path);
    if (known != NULL && !text_equal(known->string, data)) {
        return grading_refuse(grading, "perf sources: two different files are named ", path);
    }
    json_set(grading->arena, files, path, json_string(grading->arena, data));
    return true;
}

static bool collect_sources(const struct grading *grading, const struct perf_target *target, const struct perf_bundle *bundle, struct json_value *files)
{
    if (target->bundled == NULL) {
        const struct json_value *srcs = json_get_literal(target->declared, "srcs");
        for (size_t i = 0; i < srcs->count; i++) {
            if (!add_source(grading, files, srcs->members[i].key, srcs->members[i].value->string)) {
                return false;
            }
        }
        return true;
    }
    for (size_t i = 0; i < target->bundled->srcs.count; i++) {
        const struct bundle_file *file = bundle_find(&bundle->files, target->bundled->srcs.items[i]);
        if (file == NULL || !add_source(grading, files, file->path, file->data)) {
            return false;
        }
    }
    return true;
}

bool packages_write_perf(const struct grading *grading, const struct perf_targets *targets, const struct perf_bundle *bundle)
{
    const struct package_files package = {grading, "tree", "gate-perf"};
    struct json_value *files = json_new(grading->arena, JSON_OBJECT);
    struct buffer out;
    buffer_start(&out, grading->arena);
    buffer_add_string(&out, "load(\"@gate//rules:c.bzl\", \"c_perf\")\n");
    for (size_t i = 0; i < targets->count; i++) {
        add_perf_call(&out, &targets->items[i]);
        if (!collect_sources(grading, &targets->items[i], bundle, files)) {
            return false;
        }
    }
    bool written = require_free(&package) && packages_write_file(&package, build_file, buffer_text(&out));
    for (size_t i = 0; written && i < files->count; i++) {
        struct text path = files->members[i].key;
        written = packages_write_file(&package, arena_copy(grading->arena, path.bytes, path.length), files->members[i].value->string);
    }
    return written;
}

static void add_list(struct buffer *out, const char *name, struct text_list items)
{
    buffer_add_string(out, "    ");
    buffer_add_string(out, name);
    buffer_add_string(out, " = [\n");
    for (size_t i = 0; i < items.count; i++) {
        buffer_add_string(out, "        \"");
        buffer_add_text(out, items.items[i]);
        buffer_add_string(out, "\",\n");
    }
    buffer_add_string(out, "    ],\n");
}

static struct text_list perf_labels(struct arena *arena, const struct planned_module *module)
{
    struct text_list labels = {arena_allocate(arena, (module->perf_count + 1) * sizeof *labels.items), module->perf_count};
    for (size_t i = 0; i < labels.count; i++) {
        labels.items[i] = module->perf[i].target;
    }
    return labels;
}

static void add_mutants_call(struct buffer *out, const struct planned_module *module)
{
    buffer_add_string(out, "\nc_mutants(\n");
    add_attribute(out, "name", text_after_last(module->target, ':'));
    add_attribute(out, "module", module->label);
    add_list(out, "tests", module->tests);
    if (module->perf_count > 0) {
        add_list(out, "perf", perf_labels(out->arena, module));
    }
    add_list(out, "deps", module->deps);
    buffer_add_string(out, ")\n");
}

bool packages_write_mutants(const struct grading *grading, const char *tree, const struct planned_modules *modules, struct text *digest)
{
    const struct package_files package = {grading, tree, "gate-mutants"};
    struct buffer out;
    buffer_start(&out, grading->arena);
    buffer_add_string(&out, "load(\"@gate//rules:c.bzl\", \"c_mutants\")\n");
    for (size_t i = 0; i < modules->count; i++) {
        add_mutants_call(&out, &modules->items[i]);
    }
    *digest = sha256_text(grading->arena, buffer_text(&out));
    return require_free(&package) && packages_write_file(&package, build_file, buffer_text(&out));
}

static void add_replayer(struct buffer *out, const struct grading *grading, struct text replayer)
{
    static const char display[] = "root//";
    bool is_product = text_starts_with(replayer, text_of("//")) || text_starts_with(replayer, text_of(display));
    if (is_product) {
        buffer_add_text(out, grading->options.cell);
        buffer_add_text(out, text_starts_with(replayer, text_of(display)) ? (struct text){replayer.bytes + 4, replayer.length - 4} : replayer);
    } else {
        buffer_add_text(out, replayer);
    }
}

static struct text trace_name(struct arena *arena, struct text ident)
{
    return buffer_wrapped(arena, "files/", ident, ".trace");
}

static bool oracle_text(const struct grading *grading, struct text replayer, const struct text_set *due, struct text *text)
{
    struct buffer out;
    struct buffer command;
    buffer_start(&out, grading->arena);
    buffer_start(&command, grading->arena);
    buffer_add_string(&out, "load(\"@gate//rules:grade_packages.bzl\", \"generated_visibility\")\n\nnative.genrule(\n    name = \"replay\",\n    srcs = [");
    for (size_t i = 0; i < due->count; i++) {
        add_quoted(&out, trace_name(grading->arena, due->items[i]), i == 0);
    }
    buffer_add_string(&command, "mkdir -p $OUT && for f in $SRCS; do $(location ");
    add_replayer(&command, grading, replayer);
    buffer_add_string(&command, ") < $f > $OUT/${f##*/} || exit 1; done");
    buffer_add_string(&out, "],\n    out = \"traces\",\n    cmd = ");
    if (!json_write_canonical(&out, json_string(grading->arena, buffer_text(&command)), grading->failure)) {
        return false;
    }
    buffer_add_string(&out, ",\n    visibility = generated_visibility(),\n)\n");
    *text = buffer_text(&out);
    return true;
}

bool packages_write_oracle(const struct grading *grading, struct text replayer, const struct text_set *due)
{
    const struct package_files package = {grading, "tree", "gate-oracle"};
    struct text text;
    bool written = oracle_text(grading, replayer, due, &text) && packages_write_file(&package, build_file, text);
    for (size_t i = 0; written && i < due->count; i++) {
        struct text name = trace_name(grading->arena, due->items[i]);
        struct text data;
        written = file_read(grading->arena, directory_join(grading->arena, grading->options.oracle, name), &data, grading->failure) &&
                  packages_write_file(&package, arena_copy(grading->arena, name.bytes, name.length), data);
    }
    return written;
}
