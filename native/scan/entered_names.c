#include "entered_names.h"

#include "file_io.h"
#include "header_names.h"
#include "pytext.h"

#include <string.h>

static bool is_catchable(const struct failure *failure)
{
    return !failure_is_value_error(failure);
}

static bool fail_unreadable(struct work work, struct text path)
{
    struct buffer message;
    if (!is_catchable(work.failure)) {
        return false;
    }
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "cscan: header ");
    buffer_add_text(&message, path);
    buffer_add_string(&message, ", entered while a product macro is defined, cannot be read (#332): ");
    buffer_add_text(&message, work.failure->message);
    failure_clear(work.failure);
    return work_fail(work, "SystemExit", &message);
}

static bool read_names(struct entered_names *entered, struct text path, struct id_map *found)
{
    struct work work = entered->work;
    struct text bytes;
    if (memchr(path.bytes, '\0', path.length) != NULL) {
        return work_fail_literal(work, "ValueError", "embedded null byte");
    }
    if (!file_read(work.arena, path.bytes, &bytes, work.failure) ||
        !header_names_of(work, entered->names, pytext_decode(work.arena, bytes), found)) {
        return fail_unreadable(work, path);
    }
    return true;
}

static bool find_place(struct entered_names *entered, struct text path, size_t *place)
{
    unsigned path_name = names_add(entered->names, path);
    const unsigned *known = id_map_value(&entered->by_path, path_name);
    struct id_map names = {{NULL, 0, 0}, NULL, 0};
    if (known != NULL) {
        *place = *known;
        return true;
    }
    if (!read_names(entered, names_spelling(entered->names, path_name), &names)) {
        return false;
    }
    *place = entered->headers.count;
    id_map_add(entered->work.arena, &entered->by_path, path_name, (unsigned)*place);
    struct id_map *fresh = list_add(entered->work.arena, &entered->headers, sizeof *fresh);
    *fresh = names;
    return true;
}

const struct id_map *entered_names_of(struct entered_names *entered, struct scanned_file *file)
{
    if (!file->has_header_place) {
        file->has_header_place = find_place(entered, file->path, &file->header_place);
    }
    const struct id_map *headers = entered->headers.items;
    return file->has_header_place ? &headers[file->header_place] : NULL;
}
