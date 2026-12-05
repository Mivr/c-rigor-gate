#include "scanned_files.h"

#include "layout_text.h"
#include "paths.h"
#include "pytext.h"

static struct text with_slash(struct arena *arena, struct text path)
{
    return text_concat(arena, layout_normpath(arena, path), text_of("/"));
}

static struct list kept_markers(struct arena *arena, const struct list *markers)
{
    struct list kept = {NULL, 0, 0};
    for (size_t i = 0; i < markers->count; i++) {
        if (list_text(markers, i).length > 0) {
            list_add_text(arena, &kept, list_text(markers, i));
        }
    }
    return kept;
}

bool file_rules_open(struct work work, const struct file_request *request, struct file_rules *rules)
{
    struct list roots = {NULL, 0, 0};
    for (size_t i = 0; i < request->system_roots.count; i++) {
        list_add_text(work.arena, &roots, with_slash(work.arena, list_text(&request->system_roots, i)));
    }
    rules->system_roots = roots;
    rules->vendor_markers = kept_markers(work.arena, &request->vendor_markers);
    rules->gate_markers = kept_markers(work.arena, &request->gate_markers);
    rules->product_root.cell = text_of(request->product_cell);
    return output_root_of_output(work, text_of(request->out), &rules->output_root);
}

bool file_rules_open_product(struct work work, const struct file_request *request, struct file_rules *rules)
{
    return product_root_open(work, text_of(request->product_root), rules->output_root.base, &rules->product_root);
}

bool path_is_below_roots(struct arena *arena, const struct file_rules *rules, struct text path)
{
    struct text normal = with_slash(arena, path);
    for (size_t i = 0; i < rules->system_roots.count; i++) {
        if (text_starts_with(normal, list_text(&rules->system_roots, i))) {
            return true;
        }
    }
    return false;
}

static struct text below(struct text normal_with_slash, size_t root_length)
{
    size_t length = normal_with_slash.length - 1;
    return text_slice(normal_with_slash, root_length < length ? root_length : length, length);
}

bool path_below_deepest_root(struct arena *arena, const struct file_rules *rules, struct text path, struct text *relative)
{
    struct text normal = with_slash(arena, path);
    size_t deepest = 0;
    for (size_t i = 0; i < rules->system_roots.count; i++) {
        struct text root = list_text(&rules->system_roots, i);
        if (text_starts_with(normal, root) && root.length > deepest) {
            deepest = root.length;
        }
    }
    *relative = below(normal, deepest);
    return deepest > 0;
}

struct text path_below_first_root(struct arena *arena, const struct file_rules *rules, struct text path)
{
    struct text normal = with_slash(arena, path);
    for (size_t i = 0; i < rules->system_roots.count; i++) {
        struct text root = list_text(&rules->system_roots, i);
        if (text_starts_with(normal, root)) {
            return below(normal, root.length);
        }
    }
    struct text none = {NULL, 0};
    return none;
}

bool path_is_gate(struct arena *arena, const struct file_rules *rules, struct text path)
{
    struct output_tree tree;
    if (!output_root_tree(arena, &rules->output_root, path, &tree)) {
        return false;
    }
    if (!text_equal(tree.cell, rules->product_root.cell)) {
        return true;
    }
    struct buffer start;
    buffer_start(&start, arena);
    buffer_add_byte(&start, '/');
    buffer_add_text(&start, tree.cell);
    buffer_add_byte(&start, '/');
    buffer_add_text(&start, tree.tail);
    buffer_add_byte(&start, '/');
    for (size_t i = 0; i < rules->gate_markers.count; i++) {
        if (text_starts_with(buffer_text(&start), list_text(&rules->gate_markers, i))) {
            return true;
        }
    }
    return false;
}

static struct scanned_file *describe(struct scanned_files *files, struct text path, unsigned path_name)
{
    struct arena *arena = files->work.arena;
    struct scanned_file *file = arena_allocate(arena, sizeof *file);
    struct scanned_file **slot = list_add(arena, &files->files, sizeof *slot);
    struct scanned_file fresh = {.path = path, .path_name = path_name, .index = (unsigned)files->files.count - 1};
    struct text vendor_path = path;
    fresh.normal = layout_normpath(arena, path);
    fresh.compiler = path.length > 0 && path.bytes[0] == '<';
    fresh.vendor = output_root_vendor_tail(arena, &files->rules->output_root, &files->rules->vendor_markers, &vendor_path);
    fresh.system = fresh.compiler || fresh.vendor || path_is_below_roots(arena, files->rules, path);
    fresh.gate = path_is_gate(arena, files->rules, path);
    *file = fresh;
    *slot = file;
    return file;
}

struct scanned_file *scanned_files_known(const struct scanned_files *files, unsigned path_name)
{
    const unsigned *index = id_map_value(&files->by_path, path_name);
    struct scanned_file *const *items = files->files.items;
    return index == NULL ? NULL : items[*index];
}

struct scanned_file *scanned_files_find(struct scanned_files *files, struct text path)
{
    unsigned path_name = names_add(files->names, path);
    if (id_map_add(files->work.arena, &files->by_path, path_name, (unsigned)files->files.count)) {
        return describe(files, names_spelling(files->names, path_name), path_name);
    }
    return scanned_files_known(files, path_name);
}

bool scanned_files_show(struct scanned_files *files, struct scanned_file *file)
{
    struct output_tree tree;
    struct arena *arena = files->work.arena;
    struct text shown = file->path;
    if (file->is_shown) {
        return true;
    }
    bool as_written = file->system || output_root_tree(arena, &files->rules->output_root, file->path, &tree);
    if (!as_written && !product_root_relative(files->work, &files->rules->product_root, file->path, &shown)) {
        return false;
    }
    file->shown = path_display(arena, shown);
    file->is_shown = true;
    return true;
}
