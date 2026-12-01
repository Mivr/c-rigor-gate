#include "globs.h"

#include "buffer.h"
#include "pyrepr.h"
#include "repo_path.h"

#include <string.h>

static bool refuse(struct arena *arena, const char *before, struct text pattern, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, before);
    pyrepr_text(&message, pattern);
    const char *reason = repo_path_unsafe_reason(pattern);
    if (reason != NULL) {
        buffer_add_string(&message, ": ");
        buffer_add_string(&message, reason);
    }
    return failure_raise(failure, "InternalError", buffer_text(&message));
}

static bool is_double_star(struct text segment)
{
    return text_is(segment, "**");
}

static bool contains_double_star(struct text segment)
{
    for (size_t i = 0; i + 1 < segment.length; i++) {
        if (segment.bytes[i] == '*' && segment.bytes[i + 1] == '*') {
            return true;
        }
    }
    return false;
}

static size_t split(struct arena *arena, struct text path, struct text **segments)
{
    size_t count = 1;
    for (size_t i = 0; i < path.length; i++) {
        count += path.bytes[i] == '/';
    }
    *segments = arena_allocate(arena, count * sizeof **segments);
    size_t start = 0;
    size_t index = 0;
    for (size_t i = 0; i <= path.length; i++) {
        if (i == path.length || path.bytes[i] == '/') {
            (*segments)[index].bytes = path.bytes + start;
            (*segments)[index++].length = i - start;
            start = i + 1;
        }
    }
    return count;
}

bool glob_compile(struct arena *arena, struct text pattern, struct glob *glob, struct failure *failure)
{
    if (repo_path_unsafe_reason(pattern) != NULL) {
        return refuse(arena, "bad glob ", pattern, failure);
    }
    glob->pattern = pattern;
    glob->count = split(arena, pattern, &glob->segments);
    for (size_t i = 0; i < glob->count; i++) {
        if (!is_double_star(glob->segments[i]) && contains_double_star(glob->segments[i])) {
            return refuse(arena, "'**' must be a whole segment in glob ", pattern, failure);
        }
    }
    return true;
}

static bool only_stars_after(struct text pattern, size_t index)
{
    while (index < pattern.length && pattern.bytes[index] == '*') {
        index++;
    }
    return index == pattern.length;
}

static bool segment_matches(struct text pattern, struct text segment)
{
    size_t star = pattern.length;
    size_t resume = 0;
    size_t pattern_index = 0;
    for (size_t segment_index = 0; segment_index < segment.length;) {
        bool in_pattern = pattern_index < pattern.length;
        if (in_pattern && pattern.bytes[pattern_index] == '*') {
            star = pattern_index++;
            resume = segment_index;
        } else if (in_pattern && pattern.bytes[pattern_index] == segment.bytes[segment_index]) {
            pattern_index++;
            segment_index++;
        } else if (star == pattern.length) {
            return false;
        } else {
            pattern_index = star + 1;
            segment_index = ++resume;
        }
    }
    return only_stars_after(pattern, pattern_index);
}

static bool match_segments(const struct text *segments, size_t count, const struct text *parts, size_t part_count)
{
    if (count == 0) {
        return part_count == 0;
    }
    if (is_double_star(segments[0])) {
        if (count == 1) {
            return part_count >= 1;
        }
        for (size_t skip = 0; skip <= part_count; skip++) {
            if (match_segments(segments + 1, count - 1, parts + skip, part_count - skip)) {
                return true;
            }
        }
        return false;
    }
    return part_count > 0 && segment_matches(segments[0], parts[0]) &&
           match_segments(segments + 1, count - 1, parts + 1, part_count - 1);
}

struct path_parts glob_split_path(struct arena *arena, struct text path)
{
    struct path_parts split_path;
    split_path.count = split(arena, path, &split_path.parts);
    return split_path;
}

bool glob_matches(const struct glob *glob, struct path_parts path)
{
    return match_segments(glob->segments, glob->count, path.parts, path.count);
}
