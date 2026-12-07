#include "assemble.h"

#include "archive.h"
#include "declared_cell.h"
#include "directory.h"
#include "files.h"
#include "history_layout.h"
#include "json_write.h"
#include "repo_path.h"
#include "sha256.h"
#include "tree_config.h"
#include "tree_daemon.h"
#include "tree_files.h"
#include "utf8.h"

#include <string.h>

struct assembly {
    const struct grading *grading;
    struct assembled_tree *tree;
    const struct tree_overlay *overlay;
    struct history_layout layout;
    struct archive archive;
    struct gate_result notes;
    struct tree_writer product;
};

static bool is_plain(struct text mode)
{
    return text_is(mode, "100644") || text_is(mode, "100755");
}

static void add_path_note(struct assembly *assembly, struct text path, const char *reason)
{
    struct arena *arena = assembly->grading->arena;
    struct json_value *finding = result_add_finding(arena, &assembly->notes, "bad-path", SEVERITY_ERROR);
    json_put_text(arena, finding, "path", path);
    json_put_literal(arena, finding, "reason", json_literal(arena, reason));
}

static bool is_wanted(struct assembly *assembly, const struct git_entry *entry)
{
    struct arena *arena = assembly->grading->arena;
    struct utf8_problem problem;
    if (utf8_find_problem(entry->path, &problem)) {
        add_path_note(assembly, repo_path_display(arena, entry->path), "not UTF-8");
        return false;
    }
    const char *reason = repo_path_unsafe_reason(entry->path);
    if (reason != NULL) {
        add_path_note(assembly, entry->path, reason);
        return false;
    }
    struct path_parts parts = glob_split_path(arena, entry->path);
    if (layout_globs_match(&assembly->grading->product.include, parts) && layout_globs_match(&assembly->layout.always, parts)) {
        json_put_text(arena, result_add_finding(arena, &assembly->notes, "ignored-by-gate", SEVERITY_INFO), "path", entry->path);
        return false;
    }
    return layout_copies(arena, &assembly->grading->product, &assembly->layout.always, entry->path);
}

static bool write_product_file(struct assembly *assembly, const struct tree_file *file)
{
    struct arena *arena = assembly->grading->arena;
    struct text name = text_after_last(file->path, '/');
    if (memchr(file->path.bytes, '\\', file->path.length - name.length) != NULL) {
        return grading_refuse(assembly->grading, "Buck2 cannot read a directory with a backslash in its name: ", file->path);
    }
    if (!archive_add_file(&assembly->archive, file->path, file->data, assembly->grading->failure)) {
        return false;
    }
    if (memchr(name.bytes, '\\', name.length) == NULL) {
        return tree_write(&assembly->product, file);
    }
    json_put(arena, assembly->tree->product, file->path, json_string(arena, sha256_text(arena, file->data)));
    return true;
}

static bool write_entry(struct assembly *assembly, const struct git_entry *entry, struct text data)
{
    struct arena *arena = assembly->grading->arena;
    if (is_plain(entry->mode)) {
        const struct tree_file file = {entry->path, data, text_is(entry->mode, "100755")};
        return write_product_file(assembly, &file);
    }
    struct json_value *finding = result_add_finding(arena, &assembly->notes, "unsupported-entry", SEVERITY_ERROR);
    json_put_text(arena, finding, "path", entry->path);
    json_put_text(arena, finding, "mode", entry->mode);
    return true;
}

static size_t keep_wanted(struct assembly *assembly, struct git_entries *entries, struct text *blobs)
{
    size_t kept = 0;
    size_t plain = 0;
    for (size_t i = 0; i < entries->count; i++) {
        bool replaced = assembly->overlay != NULL && text_set_has(&assembly->overlay->replaced, entries->items[i].path);
        if (!replaced && is_wanted(assembly, &entries->items[i])) {
            entries->items[kept] = entries->items[i];
            kept++;
        }
    }
    entries->count = kept;
    for (size_t i = 0; i < kept; i++) {
        if (is_plain(entries->items[i].mode)) {
            blobs[plain++] = entries->items[i].blob;
        }
    }
    return plain;
}

static bool write_head(struct assembly *assembly)
{
    const struct grading *grading = assembly->grading;
    struct git git = grading_git(grading, grading_path(grading, "src"));
    struct git_entries entries;
    if (!git_list_tree(&git, grading->head, &entries)) {
        return false;
    }
    struct text *blobs = arena_allocate(grading->arena, (entries.count + 1) * sizeof *blobs);
    struct text *contents = arena_allocate(grading->arena, (entries.count + 1) * sizeof *contents);
    size_t plain = keep_wanted(assembly, &entries, blobs);
    size_t next = 0;
    if (!git_read_blobs(&git, blobs, plain, contents)) {
        return false;
    }
    for (size_t i = 0; i < entries.count; i++) {
        struct text data = is_plain(entries.items[i].mode) ? contents[next++] : text_of("");
        if (!write_entry(assembly, &entries.items[i], data)) {
            return false;
        }
    }
    return true;
}

static bool write_overlay(struct assembly *assembly)
{
    for (size_t i = 0; assembly->overlay != NULL && i < assembly->overlay->files.count; i++) {
        const struct bundle_file *item = &assembly->overlay->files.items[i];
        const struct tree_file file = {item->path, item->data, false};
        if (!layout_copies(assembly->grading->arena, &assembly->grading->product, &assembly->layout.always, item->path)) {
            return grading_refuse(assembly->grading, "a witness file the layout does not copy: ", item->path);
        }
        if (!write_product_file(assembly, &file)) {
            return false;
        }
    }
    return true;
}

static bool write_gate_entry(const struct tree_writer *writer, const struct git_entry *entry, struct text data)
{
    struct text path = buffer_wrapped(writer->grading->arena, "gate/", entry->path, "");
    const struct tree_file file = {path, data, text_is(entry->mode, "100755")};
    if (text_is(entry->mode, "120000")) {
        return tree_write_link(writer, path, data);
    }
    return is_plain(entry->mode) ? tree_write(writer, &file) : grading_refuse(writer->grading, "gate commit holds an unsupported entry: ", entry->path);
}

static bool is_left_out(struct text path)
{
    static const char *const directories[] = {"canaries/", "docs/", "native/tests/", "plan/", "products/", "selftest/", "tripwires/"};
    for (size_t i = 0; i < sizeof directories / sizeof directories[0]; i++) {
        if (text_starts_with(path, text_of(directories[i]))) {
            return true;
        }
    }
    return false;
}

static bool list_gate_tree(const struct git *git, struct text commit, struct git_entries *entries)
{
    if (!git_list_tree(git, commit, entries)) {
        return false;
    }
    size_t kept = 0;
    for (size_t i = 0; i < entries->count; i++) {
        if (!is_left_out(entries->items[i].path)) {
            entries->items[kept++] = entries->items[i];
        }
    }
    entries->count = kept;
    return true;
}

static bool write_gate(const struct tree_writer *writer, struct text *config)
{
    const struct grading *grading = writer->grading;
    struct git git = grading_git(grading, grading->gate.root);
    struct git_entries entries;
    if (!list_gate_tree(&git, grading->gate.commit, &entries)) {
        return false;
    }
    struct text *blobs = arena_allocate(grading->arena, (entries.count + 1) * sizeof *blobs);
    struct text *contents = arena_allocate(grading->arena, (entries.count + 1) * sizeof *contents);
    for (size_t i = 0; i < entries.count; i++) {
        blobs[i] = entries.items[i].blob;
    }
    bool good = git_read_blobs(&git, blobs, entries.count, contents);
    *config = text_of("");
    for (size_t i = 0; good && i < entries.count; i++) {
        bool is_config = text_is(entries.items[i].path, ".buckconfig");
        *config = is_config ? contents[i] : *config;
        good = is_config || text_is(entries.items[i].path, ".buckroot") || write_gate_entry(writer, &entries.items[i], contents[i]);
    }
    return good && (config->length > 0 || grading_refuse(grading, "the gate commit has no .buckconfig", text_of("")));
}

static bool write_scaffold(const struct tree_writer *writer, struct text gate_config)
{
    struct text text;
    if (!tree_config_text(writer->grading, gate_config, &text)) {
        return false;
    }
    const struct tree_file config = {text_of(".buckconfig"), text, false};
    const struct tree_file root = {text_of(".buckroot"), text_of(""), false};
    return tree_write(writer, &config) && tree_write(writer, &root);
}

static bool note_manifest(struct assembly *assembly)
{
    struct arena *arena = assembly->grading->arena;
    struct assembled_tree *tree = assembly->tree;
    struct text bytes;
    if (!json_canonical_bytes(arena, tree->product, &bytes, assembly->grading->failure)) {
        return false;
    }
    if (assembly->overlay == NULL) {
        declared_cell_note(assembly->grading, arena, &assembly->notes);
    }
    struct json_value *finding = result_add_finding(arena, &assembly->notes, "product-manifest", SEVERITY_INFO);
    json_put_text(arena, finding, "sha256", sha256_text(arena, bytes));
    for (size_t i = 0; i < tree->product->count; i++) {
        json_put(arena, tree->whole, tree->product->members[i].key, tree->product->members[i].value);
    }
    tree->findings = assembly->notes.findings;
    tree->archive = archive_finish(&assembly->archive);
    return true;
}

bool assemble_tree(const struct grading *grading, const struct tree_overlay *overlay, struct assembled_tree *tree)
{
    struct arena *arena = grading->arena;
    const char *root = grading_path(grading, tree->name);
    struct assembly *assembly = arena_allocate(arena, sizeof *assembly);
    struct text gate_config;
    tree->product = json_new(arena, JSON_OBJECT);
    tree->whole = json_new(arena, JSON_OBJECT);
    *assembly = (struct assembly){.grading = grading, .tree = tree, .overlay = overlay, .layout = history_layout_of(arena, &grading->product)};
    assembly->product = (struct tree_writer){grading, directory_join(arena, root, grading->options.cell), tree->product};
    struct tree_writer whole = {grading, root, tree->whole};
    result_start(arena, &assembly->notes, text_of("assemble"));
    archive_start(&assembly->archive, arena);
    if (!files_make_directory(arena, root, grading->failure) || !write_gate(&whole, &gate_config) ||
        !files_make_directory(arena, assembly->product.root, grading->failure) || !write_head(assembly) || !write_overlay(assembly) ||
        !write_scaffold(&whole, gate_config)) {
        return false;
    }
    tree->worker_image = tree_config_worker_image(arena, gate_config);
    return note_manifest(assembly);
}

static struct json_value *sorted_manifest(struct arena *arena, const struct json_value *whole)
{
    struct json_value *pairs = json_new(arena, JSON_ARRAY);
    const struct json_member *members = json_sorted_members(arena, whole);
    for (size_t i = 0; i < whole->count; i++) {
        struct json_value *pair = json_new(arena, JSON_ARRAY);
        json_append(arena, pair, json_string(arena, members[i].key));
        json_append(arena, pair, members[i].value);
        json_append(arena, pairs, pair);
    }
    return pairs;
}

bool assemble_gate_run(struct grading *grading, struct assembled_tree *tree, struct gate_result *result)
{
    struct arena *arena = grading->arena;
    result_start(arena, result, text_of("assemble"));
    tree->name = "tree";
    if (!assemble_tree(grading, NULL, tree)) {
        return false;
    }
    result->findings = tree->findings;
    json_put_text(arena, result->metadata, "gate_sha", grading->gate.commit);
    json_put_literal(arena, result->metadata, "product_files", json_integer(arena, (long long)tree->product->count));
    json_put_literal(arena, result->metadata, "manifest", sorted_manifest(arena, tree->whole));
    json_put_literal(arena, result->metadata, "worker_image", tree->worker_image);
    return true;
}
