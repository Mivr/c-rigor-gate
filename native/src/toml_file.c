#include "toml_file.h"

#include "buffer.h"
#include "file_io.h"
#include "toml_read.h"
#include "utf8.h"

static bool raise_problem(struct arena *arena, const char *name, const struct failure *inner, struct failure *failure)
{
    if (!failure_is_value_error(inner)) {
        return failure_raise(failure, inner->kind, inner->message);
    }
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, name);
    buffer_add_string(&message, " is not valid TOML: ");
    buffer_add_text(&message, inner->message);
    return failure_raise(failure, "InternalError", buffer_text(&message));
}

bool toml_file_load(struct arena *arena, const struct toml_file *file, struct json_value **document, struct failure *failure)
{
    struct toml_input input = {{"", 0}, file->extra_frames};
    struct failure inner;
    failure_clear(&inner);
    if (!file_read(arena, file->path, &input.bytes, failure)) {
        return false;
    }
    if (!utf8_require_valid(arena, input.bytes, &inner)) {
        return failure_raise(failure, "InternalError", buffer_wrapped(arena, "", text_of(file->path), ": not UTF-8"));
    }
    return toml_parse_deeper(arena, input, document, &inner) || raise_problem(arena, file->name, &inner, failure);
}
