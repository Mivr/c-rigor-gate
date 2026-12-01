#include "repo_path.h"

#include "buffer.h"
#include "utf8.h"

#include <string.h>

struct text repo_path_display(struct arena *arena, struct text raw)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    size_t offset = 0;
    while (offset < raw.length) {
        size_t length = utf8_valid_length(raw, offset);
        if (length > 0) {
            buffer_add(&out, raw.bytes + offset, length);
            offset += length;
            continue;
        }
        buffer_add_string(&out, "\\x");
        buffer_add_hex(&out, (unsigned char)raw.bytes[offset], 2);
        offset++;
    }
    return buffer_text(&out);
}

static const char *segment_reason(struct text segment)
{
    if (segment.length == 0) {
        return "empty path segment";
    }
    if (text_is(segment, ".") || text_is(segment, "..")) {
        return "dot segment";
    }
    return NULL;
}

static const char *segments_reason(struct text path)
{
    size_t start = 0;
    for (size_t i = 0; i <= path.length; i++) {
        if (i < path.length && path.bytes[i] != '/') {
            continue;
        }
        struct text segment = {path.bytes + start, i - start};
        const char *reason = segment_reason(segment);
        if (reason != NULL) {
            return reason;
        }
        start = i + 1;
    }
    return NULL;
}

const char *repo_path_unsafe_reason(struct text path)
{
    if (path.length == 0) {
        return "empty path";
    }
    if (memchr(path.bytes, '\0', path.length) != NULL) {
        return "NUL in path";
    }
    return path.bytes[0] == '/' ? "absolute path" : segments_reason(path);
}
