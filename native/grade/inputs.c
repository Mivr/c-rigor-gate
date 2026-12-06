#include "inputs.h"

#include "archive.h"
#include "base_locks.h"
#include "directory.h"
#include "file_io.h"
#include "json_write.h"
#include "product_files.h"
#include "sha256.h"
#include "tree_daemon.h"
#include "tree_files.h"

#include <string.h>

static const char *const programs[] = {"bin2c", "enum2c", "event_glue", "mutate_gen", "mutate_tool", "po2c", "rigor", "rigor-scan", "sim_merge"};

enum { PROGRAM_COUNT = sizeof programs / sizeof programs[0] };

static struct tree_writer writer_of(const struct grading *grading, const char *tree, const char *package)
{
    return (struct tree_writer){grading, tree_path(grading, tree, package), json_new(grading->arena, JSON_OBJECT)};
}

static bool add_to(const struct tree_writer *writer, const char *name, struct text data)
{
    const struct tree_file file = {text_of(name), data, false};
    return tree_write(writer, &file);
}

static bool add_archive(const struct tree_writer *writer, const char *name, struct text data)
{
    struct arena *arena = writer->grading->arena;
    struct json_value *about = json_new(arena, JSON_OBJECT);
    json_put_text(arena, about, "sha256", sha256_text(arena, data));
    json_put_literal(arena, about, "size", json_integer(arena, (long long)data.length));
    json_set(arena, writer->grading->archives, text_of(directory_join(arena, writer->root, text_of(name))), about);
    return add_to(writer, name, data);
}

bool inputs_add(const struct grading *grading, const char *tree, const struct input_file *file)
{
    const struct tree_writer writer = writer_of(grading, tree, "grade/inputs");
    return add_to(&writer, file->name, file->data);
}

bool inputs_replace(const struct grading *grading, const char *tree, const struct input_file *file)
{
    const char *path = directory_join(grading->arena, tree_path(grading, tree, "grade/inputs"), text_of(file->name));
    return file_remove_if_present(grading->arena, path, grading->failure) && inputs_add(grading, tree, file);
}

static bool copy_file(const struct tree_writer *writer, const char *name, const char *source)
{
    struct text data;
    return source == NULL || (file_read(writer->grading->arena, source, &data, writer->grading->failure) && add_to(writer, name, data));
}

static bool copy_files(const struct tree_writer *writer)
{
    const struct grading *grading = writer->grading;
    bool copied = copy_file(writer, "TASK.toml", grading->sources.task) &&
                  copy_file(writer, "approvals.resolved.json", grading_path(grading, "approvals.resolved.json")) &&
                  copy_file(writer, "sim-salt", product_files_salt(grading));
    for (size_t i = 0; copied && i < grading->given.count; i++) {
        const char *name = grading->given.items[i].bytes;
        copied = strcmp(name, "sim-salt.public") == 0 || copy_file(writer, name, product_files_find(grading, name));
    }
    return copied && copy_file(writer, "base_locks.json", base_locks_path(grading));
}

static bool pack(const struct tree_writer *writer, const char *name, const char *directory)
{
    struct archive archive;
    if (directory == NULL) {
        return true;
    }
    archive_start(&archive, writer->grading->arena);
    return archive_add_tree(&archive, directory, writer->grading->failure) && add_archive(writer, name, archive_finish(&archive));
}

static bool pack_directories(const struct tree_writer *writer)
{
    const struct grading *grading = writer->grading;
    return pack(writer, "gitfacts.tar", grading_path(grading, "gitfacts")) && pack(writer, "witness.tar", grading->options.witness) &&
           pack(writer, "oracle.tar", grading->options.oracle) && pack(writer, "perf.tar", grading->options.perf);
}

static bool add_paths(const struct tree_writer *writer, const struct json_value *product)
{
    struct arena *arena = writer->grading->arena;
    const struct json_member *members = json_sorted_members(arena, product);
    struct json_value *paths = json_new(arena, JSON_ARRAY);
    struct json_value *document = json_new(arena, JSON_OBJECT);
    struct buffer text;
    for (size_t i = 0; i < product->count; i++) {
        json_append(arena, paths, json_string(arena, members[i].key));
    }
    json_put_literal(arena, document, "product_paths", paths);
    buffer_start(&text, arena);
    return json_write_canonical(&text, document, writer->grading->failure) && add_to(writer, "product-paths.json", buffer_text(&text));
}

static bool add_program(const struct tree_writer *inputs, const struct tree_writer *tools, struct buffer *build_file, struct text name)
{
    const struct grading *grading = inputs->grading;
    struct tree_file file = {name, text_of(""), true};
    if (!file_read(grading->arena, directory_join(grading->arena, grading->gate.programs, name), &file.data, grading->failure)) {
        return false;
    }
    if (text_is(name, "rigor")) {
        return tree_write(inputs, &file);
    }
    buffer_add_string(build_file, "export_file(name = \"");
    buffer_add_text(build_file, name);
    buffer_add_string(build_file, "\", visibility = [\"PUBLIC\"])\n");
    return tree_write(tools, &file);
}

static bool check_programs(const struct grading *grading)
{
    struct directory_listing found;
    if (!directory_list(grading->arena, grading->gate.programs, &found, grading->failure)) {
        return false;
    }
    text_sort(found.names, found.count);
    bool is_exact = found.count == PROGRAM_COUNT;
    for (size_t i = 0; is_exact && i < PROGRAM_COUNT; i++) {
        is_exact = text_is(found.names[i], programs[i]);
    }
    return is_exact || grading_refuse(grading, "not the programs of the gate: ", text_of(grading->gate.programs));
}

static bool add_programs(const struct tree_writer *inputs, const char *tree)
{
    const struct tree_writer tools = writer_of(inputs->grading, tree, "grade/tools");
    struct buffer build_file;
    buffer_start(&build_file, inputs->grading->arena);
    if (!check_programs(inputs->grading)) {
        return false;
    }
    for (size_t i = 0; i < PROGRAM_COUNT; i++) {
        if (!add_program(inputs, &tools, &build_file, text_of(programs[i]))) {
            return false;
        }
    }
    return add_to(&tools, "BUCK", buffer_text(&build_file));
}

bool inputs_write(const struct grading *grading, const struct assembled_tree *tree)
{
    const struct tree_writer writer = writer_of(grading, tree->name, "grade/inputs");
    return add_to(&writer, "BUCK", text_of("")) && copy_files(&writer) && pack_directories(&writer) &&
           add_archive(&writer, "product.tar", tree->archive) && add_paths(&writer, tree->product) && add_programs(&writer, tree->name);
}

bool inputs_write_programs(const struct grading *grading, const char *tree)
{
    const struct tree_writer writer = writer_of(grading, tree, "grade/inputs");
    return add_to(&writer, "BUCK", text_of("")) && copy_file(&writer, "policy.toml", grading_beside_product(grading, "policy.toml")) &&
           add_programs(&writer, tree);
}
