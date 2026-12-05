#include "child_path.h"

#include "buffer.h"
#include "pytext.h"

#include <stdlib.h>
#include <string.h>

static const char setting[] = "PATH=";

static struct text take_entry(struct text *left)
{
    const char *colon = left->length == 0 ? NULL : memchr(left->bytes, ':', left->length);
    size_t length = colon == NULL ? left->length : (size_t)(colon - left->bytes);
    struct text entry = text_slice(*left, 0, length);
    *left = text_from(*left, colon == NULL ? length : length + 1);
    return entry;
}

struct text child_path(struct arena *arena)
{
    const char *given = getenv("PATH");
    struct text left = text_of(given == NULL ? "" : given);
    struct buffer path;
    buffer_start(&path, arena);
    while (left.length > 0) {
        struct text entry = take_entry(&left);
        if (text_starts_with(entry, text_of("/"))) {
            buffer_add_string(&path, path.length == 0 ? "" : ":");
            buffer_add_text(&path, entry);
        }
    }
    return path.length == 0 ? text_of("/usr/bin:/bin") : buffer_text(&path);
}

char **child_path_candidates(struct arena *arena, struct text path, struct text program)
{
    char **candidates = arena_allocate(arena, (path.length + 2) * sizeof *candidates);
    size_t count = 0;
    while (path.length > 0) {
        struct text entry = take_entry(&path);
        struct buffer candidate;
        buffer_start(&candidate, arena);
        buffer_add_text(&candidate, entry);
        buffer_add_string(&candidate, entry.bytes[entry.length - 1] == '/' ? "" : "/");
        buffer_add_text(&candidate, program);
        candidates[count++] = candidate.bytes;
    }
    candidates[count] = NULL;
    return candidates;
}

char **child_path_environment(struct arena *arena, struct text path, char *const *others)
{
    size_t count = 0;
    while (others[count] != NULL) {
        count++;
    }
    char **environment = arena_allocate(arena, (count + 2) * sizeof *environment);
    size_t kept = 0;
    for (size_t i = 0; i < count; i++) {
        if (strncmp(others[i], setting, strlen(setting)) != 0) {
            environment[kept++] = others[i];
        }
    }
    struct buffer own;
    buffer_start(&own, arena);
    buffer_add_string(&own, setting);
    buffer_add_text(&own, path);
    environment[kept] = own.bytes;
    environment[kept + 1] = NULL;
    return environment;
}
