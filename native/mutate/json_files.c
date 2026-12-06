#include "json_files.h"

#include "file_io.h"
#include "json_read.h"
#include "json_write.h"
#include "output_file.h"
#include "sha256.h"

#include <string.h>

struct pyaccess json_access(struct work work)
{
    return (struct pyaccess){work.arena, work.failure};
}

bool json_parse_line(struct work work, struct text line, struct json_value **value)
{
    *value = NULL;
    if (json_parse_loose(work.arena, line, value, work.failure)) {
        return true;
    }
    *value = NULL;
    if (!failure_is_value_error(work.failure)) {
        return false;
    }
    failure_clear(work.failure);
    return true;
}

bool json_file_read(struct work work, const char *path, struct json_value **value)
{
    struct text contents;
    return file_read(work.arena, path, &contents, work.failure) && json_parse_loose_bytes(work.arena, contents, value, work.failure);
}

bool json_file_name(struct work work, const struct json_value *path, const char **name)
{
    if (path->kind != JSON_STRING) {
        return pyaccess_raise_typed(json_access(work), "expected str, bytes or os.PathLike object, not ", path, "");
    }
    if (memchr(path->string.bytes, '\0', path->string.length) != NULL) {
        return work_fail_literal(work, "ValueError", "embedded null byte");
    }
    *name = arena_copy(work.arena, path->string.bytes, path->string.length);
    return true;
}

bool json_file_read_at(struct work work, const struct json_value *path, struct json_value **value)
{
    const char *name = NULL;
    return json_file_name(work, path, &name) && json_file_read(work, name, value);
}

bool json_file_bytes(struct work work, const struct json_value *value, struct text *contents)
{
    if (!json_canonical_bytes(work.arena, value, contents, NULL)) {
        return work_fail_literal(work, "RecursionError", "maximum recursion depth exceeded");
    }
    return true;
}

bool json_file_write(struct work work, const char *path, const struct json_value *value)
{
    struct text contents;
    return json_file_bytes(work, value, &contents) && output_file_write(work.arena, path, contents, work.failure);
}

struct json_value *json_file_hash(struct work work, const char *path)
{
    struct text contents;
    if (!file_read(work.arena, path, &contents, work.failure)) {
        return NULL;
    }
    struct buffer hash;
    buffer_start(&hash, work.arena);
    sha256_hex(&hash, contents);
    struct json_value *record = json_new(work.arena, JSON_OBJECT);
    json_put_literal(work.arena, record, "status", json_literal(work.arena, "ok"));
    json_put_literal(work.arena, record, "hash", json_string(work.arena, buffer_text(&hash)));
    return record;
}
