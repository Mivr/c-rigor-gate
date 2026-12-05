#include "patch_added.h"

#include "buffer.h"

#include <stdlib.h>
#include <string.h>

struct placed {
    struct text path;
    size_t index;
};

struct patch {
    struct arena *arena;
    struct patch_sections sections;
    struct placed *order;
    size_t count;
};

struct hunk_reader {
    struct arena *arena;
    struct json_value *lines;
    bool in_hunk;
    long long number;
};

struct text latin_text(struct arena *arena, struct text raw)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    for (size_t i = 0; i < raw.length; i++) {
        buffer_add_code_point(&out, (unsigned char)raw.bytes[i]);
    }
    return buffer_text(&out);
}

static bool skip(struct text line, const char *literal, size_t *offset)
{
    bool found = text_starts_with(text_from(line, *offset), text_of(literal));
    *offset += found ? text_of(literal).length : 0;
    return found;
}

static bool skip_number(struct text line, size_t *offset, long long *number)
{
    enum { MOST_DIGITS = 18 };
    size_t start = *offset;
    *number = 0;
    while (*offset < line.length && line.bytes[*offset] >= '0' && line.bytes[*offset] <= '9' && *offset - start < MOST_DIGITS) {
        *number = *number * 10 + (line.bytes[*offset] - '0');
        *offset += 1;
    }
    return *offset > start;
}

static bool skip_range(struct text line, size_t *offset, long long *number)
{
    long long ignored = 0;
    return skip_number(line, offset, number) && (!skip(line, ",", offset) || skip_number(line, offset, &ignored));
}

static bool read_header(struct hunk_reader *reader, struct text line)
{
    long long ignored = 0;
    size_t offset = 0;
    reader->in_hunk = true;
    return skip(line, "@@ -", &offset) && skip_range(line, &offset, &ignored) && skip(line, " +", &offset) &&
           skip_range(line, &offset, &reader->number) && skip(line, " @@", &offset);
}

static void add_line(struct hunk_reader *reader, struct text line)
{
    struct json_value *pair = json_new(reader->arena, JSON_ARRAY);
    json_append(reader->arena, pair, json_integer(reader->arena, reader->number));
    json_append(reader->arena, pair, json_string(reader->arena, latin_text(reader->arena, text_from(line, 1))));
    json_append(reader->arena, reader->lines, pair);
}

static const char *read_line(struct hunk_reader *reader, struct text line)
{
    if (text_starts_with(line, text_of("@@"))) {
        return read_header(reader, line) ? NULL : "unparseable hunk header";
    }
    if (!reader->in_hunk) {
        return NULL;
    }
    if (line.length == 0 || strchr("+- \\", line.bytes[0]) == NULL || line.bytes[0] == '\0') {
        return "unexpected line inside a hunk";
    }
    if (line.bytes[0] == '+') {
        add_line(reader, line);
    }
    reader->number += line.bytes[0] == '+' || line.bytes[0] == ' ' ? 1 : 0;
    return NULL;
}

static int compare_placed(const void *left, const void *right)
{
    const struct placed *first = left;
    const struct placed *second = right;
    int order = text_compare(first->path, second->path);
    return order != 0 ? order : (first->index > second->index) - (first->index < second->index);
}

static int compare_index(const void *left, const void *right)
{
    const struct placed *first = left;
    const struct placed *second = right;
    return (first->index > second->index) - (first->index < second->index);
}

static void sort_paths(struct patch *patch, const struct git_changes *changes)
{
    patch->count = changes->count;
    patch->order = arena_allocate(patch->arena, (changes->count + 1) * sizeof *patch->order);
    for (size_t i = 0; i < changes->count; i++) {
        patch->order[i] = (struct placed){changes->items[i].path, i};
    }
    qsort(patch->order, patch->count, sizeof *patch->order, compare_placed);
}

static size_t first_from(const struct patch *patch, struct text wanted)
{
    size_t low = 0;
    size_t high = patch->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (text_compare(patch->order[middle].path, wanted) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low;
}

static struct placed *matching(const struct patch *patch, struct placed own, size_t *count)
{
    struct text prefix = text_concat(patch->arena, own.path, text_of("/"));
    size_t first = first_from(patch, prefix);
    size_t end = first;
    while (end < patch->count && text_starts_with(patch->order[end].path, prefix)) {
        end++;
    }
    *count = 1 + end - first;
    struct placed *found = arena_allocate(patch->arena, *count * sizeof *found);
    found[0] = own;
    for (size_t i = first; i < end; i++) {
        found[1 + i - first] = patch->order[i];
    }
    qsort(found, *count, sizeof *found, compare_index);
    return found;
}

static const char *read_sections(const struct patch *patch, struct hunk_reader *reader, size_t index, bool last)
{
    const struct patch_owner *owner = &patch->sections.owners[index];
    size_t start = patch->sections.items[owner->first].start;
    size_t end = patch->sections.items[owner->first + owner->count - 1].end;
    const char *error = NULL;
    if (last && list_text(&patch->sections.lines, end - 1).length == 0) {
        end--;
    }
    for (size_t i = start; i < end && error == NULL; i++) {
        error = read_line(reader, list_text(&patch->sections.lines, i));
    }
    return error;
}

static struct patch_added read_added(const struct patch *patch, struct placed own)
{
    struct arena *arena = patch->arena;
    struct hunk_reader reader = {arena, json_new(arena, JSON_ARRAY), false, 0};
    size_t count = 0;
    const struct placed *found = matching(patch, own, &count);
    const char *error = NULL;
    for (size_t i = 0; i < count && error == NULL; i++) {
        error = read_sections(patch, &reader, found[i].index, i + 1 == count);
    }
    if (error != NULL) {
        return (struct patch_added){json_new(arena, JSON_ARRAY), json_literal(arena, error)};
    }
    return (struct patch_added){reader.lines, json_new(arena, JSON_NULL)};
}

bool patch_added_read(const struct git *git, struct text patch, const struct git_changes *changes, struct patch_added **added)
{
    struct patch state = {git->arena, {{NULL, 0, 0}, NULL, 0, NULL}, NULL, 0};
    if (!patch_sections_find(git, patch, changes, &state.sections)) {
        return false;
    }
    sort_paths(&state, changes);
    *added = arena_allocate(git->arena, (changes->count + 1) * sizeof **added);
    for (size_t i = 0; i < changes->count; i++) {
        bool deleted = text_is(changes->items[i].status, "D");
        (*added)[i] = deleted ? (struct patch_added){json_new(git->arena, JSON_ARRAY), json_new(git->arena, JSON_NULL)}
                              : read_added(&state, (struct placed){changes->items[i].path, i});
    }
    return true;
}
