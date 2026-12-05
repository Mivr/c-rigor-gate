#include "history.h"

#include "directory.h"
#include "files.h"
#include "json_write.h"
#include "pyrepr.h"

static const char file_name[] = "gitfacts.json";

struct json_value *history_document(struct arena *arena, const struct history *history)
{
    struct json_value *document = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, document, "version", json_integer(arena, 1));
    json_put_literal(arena, document, "base", json_string(arena, history->range.base));
    json_put_literal(arena, document, "head", json_string(arena, history->range.head));
    json_put_literal(arena, document, "merge_base", json_string(arena, history->merge_base));
    json_put_literal(arena, document, "changed", history->changed);
    json_put_literal(arena, document, "tree", history->tree);
    json_put_literal(arena, document, "frozen", history->frozen);
    return document;
}

static bool refuse_name(struct pyaccess access, struct text name)
{
    struct buffer message;
    buffer_start(&message, access.arena);
    buffer_add_string(&message, "gitfacts: odd blob id ");
    pyrepr_text(&message, name);
    return pyaccess_raise(access, "InternalError", buffer_text(&message));
}

static bool write_blobs(struct pyaccess access, const char *directory, const struct history *history)
{
    for (size_t i = 0; i < history->blobs.names.count; i++) {
        struct text name = history->blobs.names.items[i];
        if (!git_is_commit_id(name)) {
            return refuse_name(access, name);
        }
        if (!files_create(access.arena, directory_join(access.arena, directory, name), history->blobs.contents[i], access.failure)) {
            return false;
        }
    }
    return true;
}

static bool seal(struct pyaccess access, const char *directory, const struct history *history)
{
    for (size_t i = 0; i < history->blobs.names.count; i++) {
        if (!files_make_read_only(access.arena, directory_join(access.arena, directory, history->blobs.names.items[i]), access.failure)) {
            return false;
        }
    }
    return true;
}

bool history_write(struct pyaccess access, const char *directory, const struct history *history)
{
    const char *blobs = directory_join(access.arena, directory, text_of("blobs"));
    const char *path = directory_join(access.arena, directory, text_of(file_name));
    struct text bytes;
    return files_make_directories(access.arena, blobs, false, access.failure) && write_blobs(access, blobs, history) &&
           json_canonical_bytes(access.arena, history_document(access.arena, history), &bytes, access.failure) &&
           file_write_atomic(access.arena, path, bytes, access.failure) && seal(access, blobs, history) &&
           files_make_read_only(access.arena, path, access.failure);
}
