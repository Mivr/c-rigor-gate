#include "output_root.h"

#include "file_io.h"
#include "layout_text.h"
#include "paths.h"
#include "pyrepr.h"
#include "pytext.h"

static const char output_directory[] = "buck-out";

enum { OUTPUT_PATH_PARTS = 4 };

static bool is_output_kind(struct text part)
{
    return text_is(part, "gen") || text_is(part, "art");
}

static void add_prefix(struct arena *arena, struct output_root *root, struct text directory, struct text version)
{
    struct buffer prefix;
    buffer_start(&prefix, arena);
    if (directory.length > 0) {
        buffer_add_text(&prefix, text_is(directory, "/") ? text_of("") : directory);
        buffer_add_byte(&prefix, '/');
    }
    buffer_add_string(&prefix, output_directory);
    buffer_add_byte(&prefix, '/');
    buffer_add_text(&prefix, version);
    root->prefixes[root->prefix_count++] = buffer_text(&prefix);
}

void output_root_open(struct arena *arena, struct text version, struct text base, struct output_root *root)
{
    root->base = base;
    root->prefix_count = 0;
    if (base.length > 0) {
        add_prefix(arena, root, layout_normpath(arena, base), version);
    }
    add_prefix(arena, root, text_of(""), version);
}

bool output_root_of_output(struct work work, struct text out, struct output_root *root)
{
    struct list parts = pytext_split_on(work.arena, layout_normpath(work.arena, out), '/');
    bool absolute = out.length > 0 && out.bytes[0] == '/';
    if (absolute || parts.count < OUTPUT_PATH_PARTS || !text_is(list_text(&parts, 0), output_directory) ||
        !is_output_kind(list_text(&parts, 2))) {
        struct buffer message;
        buffer_start(&message, work.arena);
        buffer_add_string(&message, "not a Buck2 output path: ");
        pyrepr_text(&message, out);
        return work_fail(work, "ValueError", &message);
    }
    struct text base;
    if (!file_current_directory(work.arena, &base, work.failure)) {
        return false;
    }
    output_root_open(work.arena, list_text(&parts, 1), base, root);
    return true;
}

static bool split_tree(struct text rest, struct output_tree *tree)
{
    tree->kind = path_first_part(rest);
    if (!is_output_kind(tree->kind) || tree->kind.length + 1 >= rest.length) {
        return false;
    }
    struct text after_kind = text_from(rest, tree->kind.length + 1);
    tree->cell = path_first_part(after_kind);
    if (tree->cell.length + 1 >= after_kind.length) {
        return false;
    }
    tree->tail = text_from(after_kind, tree->cell.length + 1);
    return true;
}

bool output_root_tree(struct arena *arena, const struct output_root *root, struct text path, struct output_tree *tree)
{
    struct text normal = layout_normpath(arena, path);
    for (size_t i = 0; i < root->prefix_count; i++) {
        if (path_is_under(normal, root->prefixes[i])) {
            return split_tree(text_from(normal, root->prefixes[i].length + 1), tree);
        }
        if (text_equal(normal, root->prefixes[i])) {
            return false;
        }
    }
    return false;
}

bool output_root_vendor_tail(struct arena *arena, const struct output_root *root, const struct list *markers, struct text *path)
{
    struct output_tree tree;
    if (!output_root_tree(arena, root, *path, &tree)) {
        return false;
    }
    struct buffer start;
    buffer_start(&start, arena);
    buffer_add_byte(&start, '/');
    buffer_add_text(&start, tree.kind);
    buffer_add_byte(&start, '/');
    buffer_add_text(&start, tree.cell);
    buffer_add_byte(&start, '/');
    buffer_add_text(&start, tree.tail);
    buffer_add_byte(&start, '/');
    for (size_t i = 0; i < markers->count; i++) {
        if (text_starts_with(buffer_text(&start), list_text(markers, i))) {
            *path = text_from(buffer_text(&start), list_text(markers, i).length);
            return true;
        }
    }
    return false;
}
