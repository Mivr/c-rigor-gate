#include "unit_files.h"

#include "file_io.h"
#include "layout_text.h"
#include "paths.h"
#include "pytext.h"

#include <string.h>

static struct unit_file *describe(struct unit_files *files, struct text path)
{
    struct arena *arena = files->work.arena;
    struct unit_file *file = arena_allocate(arena, sizeof *file);
    struct unit_file **slot = list_add(arena, &files->files, sizeof *slot);
    struct text vendor_tail = path;
    memset(file, 0, sizeof *file);
    file->path = path;
    file->compiler = path.length > 0 && path.bytes[0] == '<';
    bool vendor = output_root_vendor_tail(arena, &files->rules->output_root, &files->rules->vendor_markers, &vendor_tail);
    file->vendor_library = vendor ? path_first_part(vendor_tail) : text_of("");
    file->system = file->compiler || vendor || path_is_below_roots(arena, files->rules, path);
    file->gate = path_is_gate(arena, files->rules, path);
    *slot = file;
    return file;
}

struct unit_file *unit_files_at(const struct unit_files *files, size_t index)
{
    struct unit_file *const *items = files->files.items;
    return items[index];
}

struct unit_file *unit_files_find(struct unit_files *files, struct text path)
{
    unsigned name = names_add(files->names, path);
    if (id_map_add(files->work.arena, &files->by_path, name, (unsigned)files->files.count)) {
        return describe(files, names_spelling(files->names, name));
    }
    return unit_files_at(files, *id_map_value(&files->by_path, name));
}

static struct text display(struct arena *arena, struct text path)
{
    struct text headers = text_of("/buck-headers/");
    bool in_headers = text_find(path, headers, 0) < path.length;
    return path_display(arena, in_headers ? path : layout_normpath(arena, path));
}

static struct text below_root(const struct unit_files *files, struct text path)
{
    bool absolute = path.length > 0 && path.bytes[0] == '/';
    struct text below = absolute ? product_root_below(&files->rules->product_root, path) : path;
    return below.length > 0 ? below : path;
}

struct text unit_files_show(struct unit_files *files, struct unit_file *file)
{
    struct output_tree tree;
    struct arena *arena = files->work.arena;
    struct text shown = file->path;
    if (file->is_shown || files->work.failure->raised) {
        return file->shown;
    }
    bool as_written = file->system || output_root_tree(arena, &files->rules->output_root, file->path, &tree);
    if (as_written && !file->system) {
        shown = below_root(files, file->path);
    }
    if (as_written || product_root_relative(files->work, &files->rules->product_root, file->path, &shown)) {
        file->shown = display(arena, shown);
        file->is_shown = true;
    }
    return file->shown;
}

static size_t count_newlines(struct text data)
{
    size_t count = 0;
    const char *end = data.bytes + data.length;
    const char *next = data.length == 0 ? NULL : memchr(data.bytes, '\n', data.length);
    while (next != NULL) {
        count++;
        next = memchr(next + 1, '\n', (size_t)(end - next) - 1);
    }
    return count;
}

static void index_lines(struct arena *arena, struct text data, struct source_bytes *source)
{
    size_t start = 0;
    source->data = data;
    source->newlines = arena_allocate(arena, count_newlines(data) * sizeof *source->newlines);
    while (start < data.length) {
        const char *next = memchr(data.bytes + start, '\n', data.length - start);
        size_t end = next == NULL ? data.length : (size_t)(next - data.bytes);
        if (next != NULL) {
            source->newlines[source->newline_count++] = end;
        }
        source->longest_line = end - start > source->longest_line ? end - start : source->longest_line;
        source->line_count++;
        start = end + 1;
    }
}

static bool fail_read(struct unit_files *files, const struct unit_file *file)
{
    struct buffer message;
    buffer_start(&message, files->work.arena);
    buffer_add_string(&message, "cannot read ");
    buffer_add_text(&message, file->path);
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, files->work.failure->message);
    failure_clear(files->work.failure);
    return work_fail(files->work, "ScanError", &message);
}

bool unit_files_read(struct unit_files *files, struct unit_file *file)
{
    struct text data;
    if (file->is_read || files->work.failure->raised) {
        return file->is_read;
    }
    if (memchr(file->path.bytes, '\0', file->path.length) != NULL) {
        return work_fail_literal(files->work, "ValueError", "embedded null byte");
    }
    if (!file_read(files->work.arena, file->path.bytes, &data, files->work.failure)) {
        return fail_read(files, file);
    }
    index_lines(files->work.arena, data, &file->source);
    file->is_read = true;
    return true;
}

long long source_line(const struct source_bytes *source, size_t offset)
{
    size_t low = 0;
    size_t high = source->newline_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (source->newlines[middle] < offset) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return (long long)low + 1;
}
