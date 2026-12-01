#include "layout_text.h"

#include "buffer.h"
#include "file_io.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <string.h>

static struct text decoded(struct arena *arena, struct text raw, bool escape)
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
        length = escape ? 1 : utf8_invalid_length(raw, offset);
        buffer_add_code_point(&out, escape ? 0xDC00 | (unsigned char)raw.bytes[offset] : 0xFFFD);
        offset += length;
    }
    return buffer_text(&out);
}

struct text layout_escaped(struct arena *arena, struct text raw)
{
    return decoded(arena, raw, true);
}

struct text layout_replaced(struct arena *arena, struct text raw)
{
    return decoded(arena, raw, false);
}

static struct code_points code_points_of(struct arena *arena, struct text value)
{
    struct code_points points = {arena_allocate(arena, (value.length + 1) * sizeof(unsigned long)), 0};
    size_t offset = 0;
    while (offset < value.length) {
        size_t length = 1;
        points.items[points.count++] = utf8_decode(value, offset, &length);
        offset += length;
    }
    return points;
}

struct text layout_lower(struct arena *arena, struct text value)
{
    struct code_points points = unicode_casefold(arena, unicode_normalize(arena, code_points_of(arena, value), false));
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    for (size_t i = 0; i < points.count; i++) {
        buffer_add_code_point(&out, points.items[i]);
    }
    return buffer_text(&out);
}

struct text layout_dirname(struct text path)
{
    size_t end = path.length;
    while (end > 0 && path.bytes[end - 1] != '/') {
        end--;
    }
    size_t head = end;
    while (head > 0 && path.bytes[head - 1] == '/') {
        head--;
    }
    struct text result = {path.bytes, head == 0 ? end : head};
    return result;
}

struct text layout_join(struct arena *arena, struct text directory, struct text name)
{
    if (directory.length == 0 || (name.length > 0 && name.bytes[0] == '/')) {
        return name;
    }
    size_t slash = directory.bytes[directory.length - 1] == '/' ? 0 : 1;
    char *joined = arena_allocate(arena, directory.length + slash + name.length);
    memcpy(joined, directory.bytes, directory.length);
    memcpy(joined + directory.length, "/", slash);
    if (name.length > 0) {
        memcpy(joined + directory.length + slash, name.bytes, name.length);
    }
    return (struct text){joined, directory.length + slash + name.length};
}

struct path_pieces {
    struct text *items;
    size_t count;
};

static bool keeps_parent(const struct path_pieces *kept, bool rooted)
{
    return (!rooted && kept->count == 0) || (kept->count > 0 && text_is(kept->items[kept->count - 1], ".."));
}

static void normal_step(struct path_pieces *kept, struct text piece, bool rooted)
{
    if (piece.length == 0 || text_is(piece, ".")) {
        return;
    }
    if (!text_is(piece, "..") || keeps_parent(kept, rooted)) {
        kept->items[kept->count++] = piece;
    } else if (kept->count > 0) {
        kept->count--;
    }
}

static size_t leading_slashes(struct text path)
{
    size_t count = 0;
    while (count < path.length && path.bytes[count] == '/') {
        count++;
    }
    return count == 0 ? 0 : count == 2 ? 2 : 1;
}

static size_t piece_count(struct text path)
{
    size_t count = 1;
    for (size_t i = 0; i < path.length; i++) {
        count += path.bytes[i] == '/';
    }
    return count;
}

static struct path_pieces normal_pieces(struct arena *arena, struct text path, bool rooted)
{
    struct path_pieces kept = {arena_allocate(arena, piece_count(path) * sizeof(struct text)), 0};
    size_t start = 0;
    for (size_t i = 0; i <= path.length; i++) {
        if (i == path.length || path.bytes[i] == '/') {
            normal_step(&kept, (struct text){path.bytes + start, i - start}, rooted);
            start = i + 1;
        }
    }
    return kept;
}

struct text layout_normpath(struct arena *arena, struct text path)
{
    size_t slashes = leading_slashes(path);
    struct path_pieces kept = normal_pieces(arena, path, slashes > 0);
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "//", slashes);
    for (size_t i = 0; i < kept.count; i++) {
        buffer_add(&out, "/", i == 0 ? 0 : 1);
        buffer_add_text(&out, kept.items[i]);
    }
    if (out.length == 0) {
        buffer_add_byte(&out, '.');
    }
    buffer_add(&out, "", 0);
    return buffer_text(&out);
}

static bool refuse_surrogate(struct arena *arena, unsigned long code_point, size_t position, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "'utf-8' codec can't encode character '\\u");
    buffer_add_hex(&message, code_point, 4);
    buffer_add_string(&message, "' in position ");
    buffer_add_unsigned(&message, position);
    buffer_add_string(&message, ": surrogates not allowed");
    return failure_raise(failure, "UnicodeEncodeError", buffer_text(&message));
}

static bool add_os_character(struct buffer *out, struct text value, size_t *offset, unsigned long *refused)
{
    size_t length = 1;
    unsigned long code_point = utf8_decode(value, *offset, &length);
    bool surrogate = code_point >= 0xD800 && code_point <= 0xDFFF;
    if (surrogate && (code_point < 0xDC80 || code_point > 0xDCFF)) {
        *refused = code_point;
        return false;
    }
    if (surrogate) {
        buffer_add_byte(out, (char)(code_point & 0xFF));
    } else {
        buffer_add(out, value.bytes + *offset, length);
    }
    *offset += length;
    return true;
}

bool layout_os_path(struct arena *arena, struct text value, const char **path, struct failure *failure)
{
    struct buffer out;
    buffer_start(&out, arena);
    size_t offset = 0;
    unsigned long refused = 0;
    for (size_t position = 0; offset < value.length; position++) {
        if (!add_os_character(&out, value, &offset, &refused)) {
            return refuse_surrogate(arena, refused, position, failure);
        }
    }
    if (out.length > 0 && memchr(out.bytes, '\0', out.length) != NULL) {
        return failure_raise(failure, "ValueError", text_of("embedded null byte"));
    }
    buffer_add(&out, "", 1);
    *path = out.bytes;
    return true;
}

bool layout_read(struct arena *arena, struct text path, struct text *bytes, struct failure *failure)
{
    const char *full = NULL;
    return layout_os_path(arena, path, &full, failure) && file_read(arena, full, bytes, failure);
}
