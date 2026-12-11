#include "patch_added.h"

#include "buffer.h"

#include <string.h>

struct patch {
    struct arena *arena;
    struct patch_sections sections;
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

static const char *read_section(const struct patch *patch, struct hunk_reader *reader, size_t section, bool last)
{
    size_t start = patch->sections.items[section].start;
    size_t end = patch->sections.items[section].end;
    const char *error = NULL;
    if (last && list_text(&patch->sections.lines, end - 1).length == 0) {
        end--;
    }
    for (size_t i = start; i < end && error == NULL; i++) {
        error = read_line(reader, list_text(&patch->sections.lines, i));
    }
    return error;
}

static struct patch_added read_added(const struct patch *patch, size_t index, bool type_change)
{
    struct arena *arena = patch->arena;
    struct hunk_reader reader = {arena, json_new(arena, JSON_ARRAY), false, 0};
    const struct patch_owner *owner = &patch->sections.owners[index];
    const char *error = NULL;
    for (size_t i = 0; i < owner->count && error == NULL; i++) {
        reader.in_hunk = reader.in_hunk && !type_change;
        error = read_section(patch, &reader, owner->first + i, i + 1 == owner->count);
    }
    if (error != NULL) {
        return (struct patch_added){json_new(arena, JSON_ARRAY), json_literal(arena, error)};
    }
    return (struct patch_added){reader.lines, json_new(arena, JSON_NULL)};
}

bool patch_added_read(const struct git *git, struct text patch, const struct git_changes *changes, struct patch_added **added)
{
    struct patch state = {git->arena, {{NULL, 0, 0}, NULL, 0, NULL}};
    if (!patch_sections_find(git, patch, changes, &state.sections)) {
        return false;
    }
    *added = arena_allocate(git->arena, (changes->count + 1) * sizeof **added);
    for (size_t i = 0; i < changes->count; i++) {
        bool deleted = text_is(changes->items[i].status, "D");
        (*added)[i] = deleted ? (struct patch_added){json_new(git->arena, JSON_ARRAY), json_new(git->arena, JSON_NULL)}
                              : read_added(&state, i, text_is(changes->items[i].status, "T"));
    }
    return true;
}
