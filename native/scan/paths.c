#include "paths.h"

#include "layout_text.h"
#include "pytext.h"

enum { HASH_SEGMENT_LENGTH = 16 };

struct text path_join(struct arena *arena, struct text directory, struct text name)
{
    if ((name.length > 0 && name.bytes[0] == '/') || directory.length == 0) {
        return name;
    }
    bool ends_in_slash = directory.bytes[directory.length - 1] == '/';
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_text(&out, directory);
    buffer_add_string(&out, ends_in_slash ? "" : "/");
    buffer_add_text(&out, name);
    return buffer_text(&out);
}

struct text path_absolute(struct arena *arena, struct text base, struct text path)
{
    return layout_normpath(arena, path_join(arena, base, path));
}

struct text path_first_part(struct text path)
{
    return text_slice(path, 0, text_find(path, text_of("/"), 0));
}

bool path_is_under(struct text path, struct text directory)
{
    return path.length > directory.length && path.bytes[directory.length] == '/' && text_starts_with(path, directory);
}

static bool is_hash_segment(struct text part)
{
    bool newline = part.length == HASH_SEGMENT_LENGTH + 1 && part.bytes[HASH_SEGMENT_LENGTH] == '\n';
    if (part.length != HASH_SEGMENT_LENGTH && !newline) {
        return false;
    }
    for (size_t i = 0; i < HASH_SEGMENT_LENGTH; i++) {
        bool digit = part.bytes[i] >= '0' && part.bytes[i] <= '9';
        if (!digit && (part.bytes[i] < 'a' || part.bytes[i] > 'f')) {
            return false;
        }
    }
    return true;
}

struct text path_display(struct arena *arena, struct text path)
{
    struct text headers = text_of("/buck-headers/");
    size_t found = text_find(path, headers, 0);
    if (found < path.length) {
        return text_from(path, found + headers.length);
    }
    struct list parts = pytext_split_on(arena, path, '/');
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    for (size_t i = 0; i < parts.count; i++) {
        struct text part = list_text(&parts, i);
        buffer_add_string(&out, i == 0 ? "" : "/");
        buffer_add_text(&out, is_hash_segment(part) ? text_of("~") : part);
    }
    return buffer_text(&out);
}
