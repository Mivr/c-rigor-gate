#define _POSIX_C_SOURCE 200809L
#include "bundle_files.h"

#include "buffer.h"
#include "file_io.h"
#include "pyrepr.h"
#include "repo_path.h"
#include "utf8.h"

#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

struct walk_state {
    const struct bundle_reader *reader;
    const char *root;
    struct buffer pending;
    struct buffer found;
};

bool bundle_fail(const struct bundle_reader *reader, const char *what, struct text detail)
{
    struct buffer message;
    buffer_start(&message, reader->context->arena);
    buffer_add_string(&message, reader->prefix);
    buffer_add_string(&message, what);
    buffer_add_text(&message, detail);
    return judge_internal_error(reader->context, buffer_text(&message));
}

static bool listed_problem(const struct bundle_reader *reader, const char *what, const char *path, const struct failure *inner)
{
    struct buffer detail;
    buffer_start(&detail, reader->context->arena);
    buffer_add_string(&detail, path);
    buffer_add_string(&detail, ": ");
    buffer_add_text(&detail, inner->message);
    return bundle_fail(reader, what, buffer_text(&detail));
}

static bool os_problem(const struct bundle_reader *reader, const char *what, const char *path, int error_number)
{
    struct failure inner;
    failure_clear(&inner);
    file_os_error(reader->context->arena, error_number, path, &inner);
    return listed_problem(reader, what, path, &inner);
}

bool bundle_kind_of(const struct bundle_reader *reader, const char *path, enum bundle_kind *kind)
{
    struct stat status;
    if (lstat(path, &status) != 0) {
        return os_problem(reader, "cannot stat ", path, errno);
    }
    *kind = S_ISDIR(status.st_mode) ? BUNDLE_DIRECTORY : S_ISREG(status.st_mode) ? BUNDLE_REGULAR : BUNDLE_SPECIAL;
    *kind = S_ISLNK(status.st_mode) ? BUNDLE_LINK : *kind;
    return true;
}

bool bundle_list(const struct bundle_reader *reader, const char *path, struct directory_listing *listing)
{
    struct failure inner;
    failure_clear(&inner);
    if (!directory_list(reader->context->arena, path, listing, &inner)) {
        return listed_problem(reader, "cannot list ", path, &inner);
    }
    for (size_t i = 0; i < listing->count; i++) {
        struct utf8_problem problem;
        if (utf8_find_problem(listing->names[i], &problem)) {
            return bundle_fail(reader, "non-UTF-8 name in ", text_of(path));
        }
    }
    return true;
}

bool bundle_read_regular(const struct bundle_reader *reader, const char *path, struct text *data)
{
    int descriptor = open(path, O_RDONLY | O_NOFOLLOW | O_NONBLOCK | O_CLOEXEC);
    if (descriptor < 0) {
        return os_problem(reader, "cannot open ", path, errno);
    }
    struct stat status;
    bool regular = fstat(descriptor, &status) == 0 && S_ISREG(status.st_mode);
    bool read = regular && file_read_descriptor(reader->context->arena, descriptor, data);
    int problem = errno;
    close(descriptor);
    if (!regular) {
        return bundle_fail(reader, "not a regular file: ", text_of(path));
    }
    return read || file_os_error(reader->context->arena, problem, NULL, reader->context->failure);
}

static struct text child_of(struct arena *arena, struct text rel, struct text name)
{
    struct buffer child;
    buffer_start(&child, arena);
    buffer_add_text(&child, rel);
    buffer_add_string(&child, rel.length > 0 ? "/" : "");
    buffer_add_text(&child, name);
    return buffer_text(&child);
}

static bool shown_problem(const struct walk_state *state, const char *what, struct text rel)
{
    struct buffer detail;
    buffer_start(&detail, state->reader->context->arena);
    buffer_add_string(&detail, state->reader->shown);
    buffer_add_text(&detail, rel);
    return bundle_fail(state->reader, what, buffer_text(&detail));
}

static bool unsafe(const struct walk_state *state, struct text child)
{
    const char *reason = repo_path_unsafe_reason(child);
    if (reason == NULL) {
        return false;
    }
    struct buffer detail;
    buffer_start(&detail, state->reader->context->arena);
    pyrepr_text(&detail, child);
    buffer_add_string(&detail, ": ");
    buffer_add_string(&detail, reason);
    bundle_fail(state->reader, "bad path ", buffer_text(&detail));
    return true;
}

static bool visit(struct walk_state *state, struct text child)
{
    struct arena *arena = state->reader->context->arena;
    const char *path = directory_join(arena, state->root, child);
    enum bundle_kind kind = BUNDLE_SPECIAL;
    struct bundle_file file = {child, {"", 0}};
    if (unsafe(state, child) || !bundle_kind_of(state->reader, path, &kind)) {
        return false;
    }
    if (kind == BUNDLE_DIRECTORY) {
        buffer_add(&state->pending, (const char *)&child, sizeof child);
        return true;
    }
    if (kind == BUNDLE_REGULAR) {
        bool read = bundle_read_regular(state->reader, path, &file.data);
        buffer_add(&state->found, (const char *)&file, sizeof file);
        return read;
    }
    return shown_problem(state, kind == BUNDLE_LINK ? "symlink " : "special file ", child);
}

static bool visit_directory(struct walk_state *state, struct text rel)
{
    struct directory_listing listing;
    struct arena *arena = state->reader->context->arena;
    const char *path = rel.length > 0 ? directory_join(arena, state->root, rel) : state->root;
    if (!bundle_list(state->reader, path, &listing)) {
        return false;
    }
    if (listing.count == 0 && (rel.length > 0 || state->reader->refuse_empty_root)) {
        return shown_problem(state, "empty directory ", rel);
    }
    for (size_t i = 0; i < listing.count; i++) {
        if (!visit(state, child_of(arena, rel, listing.names[i]))) {
            return false;
        }
    }
    return true;
}

static int compare_files(const void *left, const void *right)
{
    return text_compare(((const struct bundle_file *)left)->path, ((const struct bundle_file *)right)->path);
}

bool bundle_walk(const struct bundle_reader *reader, const char *root, struct bundle_files *files)
{
    struct walk_state state = {reader, root, {NULL, NULL, 0, 0}, {NULL, NULL, 0, 0}};
    struct text rel = {"", 0};
    buffer_start(&state.pending, reader->context->arena);
    buffer_start(&state.found, reader->context->arena);
    buffer_add(&state.pending, (const char *)&rel, sizeof rel);
    while (state.pending.length > 0) {
        state.pending.length -= sizeof rel;
        rel = *(const struct text *)(const void *)(state.pending.bytes + state.pending.length);
        if (!visit_directory(&state, rel)) {
            return false;
        }
    }
    files->items = (struct bundle_file *)(void *)state.found.bytes;
    files->count = state.found.length / sizeof *files->items;
    if (files->count > 1) {
        qsort(files->items, files->count, sizeof *files->items, compare_files);
    }
    return true;
}

const struct bundle_file *bundle_find(const struct bundle_files *files, struct text path)
{
    struct bundle_file key = {path, {"", 0}};
    if (files->count == 0) {
        return NULL;
    }
    return bsearch(&key, files->items, files->count, sizeof key, compare_files);
}
