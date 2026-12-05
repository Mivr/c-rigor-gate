#include "pylines.h"

#include "buffer.h"
#include "file_io.h"
#include "utf8.h"

#include <string.h>

static struct text with_plain_newlines(struct arena *arena, struct text input)
{
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < input.length; i++) {
        if (input.bytes[i] != '\r') {
            buffer_add_byte(&out, input.bytes[i]);
        } else if (i + 1 == input.length || input.bytes[i + 1] != '\n') {
            buffer_add_byte(&out, '\n');
        }
    }
    return buffer_text(&out);
}

bool pylines_decode(struct arena *arena, struct text raw, struct text *contents, struct failure *failure)
{
    if (!utf8_require_valid(arena, raw, failure)) {
        return false;
    }
    *contents = raw.length > 0 && memchr(raw.bytes, '\r', raw.length) != NULL ? with_plain_newlines(arena, raw) : raw;
    return true;
}

bool pylines_read_text(struct arena *arena, const char *path, struct text *contents, struct failure *failure)
{
    struct text raw;
    return file_read(arena, path, &raw, failure) && pylines_decode(arena, raw, contents, failure);
}
