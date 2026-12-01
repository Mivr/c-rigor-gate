#include "product_root.h"

#include "layout_text.h"
#include "paths.h"
#include "pyrepr.h"
#include "pytext.h"

#include <string.h>

static bool matches_cell(struct text rendered, struct text cell, bool *nested)
{
    bool dotted = text_is(path_first_part(rendered), ".");
    if (dotted && rendered.length == 1) {
        *nested = false;
        return true;
    }
    *nested = true;
    return text_equal(dotted ? text_from(rendered, 2) : rendered, cell) && text_find(cell, text_of("/"), 0) == cell.length;
}

bool product_root_open(struct work work, struct text rendered, struct text base, struct product_root *root)
{
    if (root->cell.length == 0) {
        return work_fail_literal(work, "ValueError", "no product cell");
    }
    if (!matches_cell(rendered, root->cell, &root->nested)) {
        struct buffer message;
        buffer_start(&message, work.arena);
        buffer_add_string(&message, "the cell root ");
        pyrepr_text(&message, rendered);
        buffer_add_string(&message, " is neither the project root nor the directory of the cell ");
        pyrepr_text(&message, root->cell);
        return work_fail(work, "ValueError", &message);
    }
    root->base = base.length == 0 ? base : layout_normpath(work.arena, base);
    return true;
}

bool product_root_holds(const struct product_root *root, struct text path)
{
    return root->nested && path.length > 0 && path.bytes[0] != '/' && text_equal(path_first_part(path), root->cell);
}

static bool refuse(struct work work, struct text path, const char *reason, struct text cell)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_text(&message, path);
    buffer_add_string(&message, reason);
    pyrepr_text(&message, cell);
    return work_fail(work, "PathRefused", &message);
}

static bool refuse_outside_cell(struct work work, struct text path, struct text cell)
{
    struct buffer reason;
    buffer_start(&reason, work.arena);
    buffer_add_string(&reason, " is not under ");
    buffer_add_text(&reason, cell);
    buffer_add_string(&reason, "/, the directory of the cell ");
    return refuse(work, path, reason.bytes, cell);
}

static struct text below_working_directory(const struct product_root *root, struct text path)
{
    bool below = root->base.length > 1 && path_is_under(path, root->base);
    return below ? text_from(path, root->base.length + 1) : text_of("");
}

static bool leaves_cell(struct arena *arena, struct text rest)
{
    struct text normal = rest.length == 0 ? rest : layout_normpath(arena, rest);
    struct text first = path_first_part(normal);
    bool empty = normal.length == 0 || text_is(normal, ".") || normal.bytes[0] == '/';
    return empty || text_is(first, "..") || text_is(first, "buck-out");
}

static bool strip_cell(struct work work, const struct product_root *root, struct text *path)
{
    if (!root->nested) {
        return true;
    }
    if (!text_equal(path_first_part(*path), root->cell)) {
        return refuse_outside_cell(work, *path, root->cell);
    }
    *path = text_from(*path, root->cell.length + (path->length > root->cell.length ? 1 : 0));
    return true;
}

bool product_root_relative(struct work work, const struct product_root *root, struct text path, struct text *relative)
{
    if (path.length == 0 || memchr(path.bytes, '\0', path.length) != NULL) {
        struct buffer message;
        buffer_start(&message, work.arena);
        buffer_add_string(&message, "not a path: ");
        pyrepr_text(&message, path);
        return work_fail(work, "PathRefused", &message);
    }
    struct text inside = path.bytes[0] == '/' ? below_working_directory(root, path) : path;
    if (inside.length == 0) {
        return refuse(work, path, " is outside the working directory, no source of the cell ", root->cell);
    }
    *relative = inside;
    if (!strip_cell(work, root, relative)) {
        return false;
    }
    return !leaves_cell(work.arena, *relative) || refuse(work, inside, " is no source of the cell ", root->cell);
}
