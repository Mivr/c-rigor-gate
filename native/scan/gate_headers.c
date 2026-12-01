#include "gate_headers.h"

#include "directives.h"
#include "file_io.h"
#include "header_names.h"
#include "layout_text.h"
#include "lexer.h"
#include "pyrepr.h"
#include "pytext.h"
#include "tokens.h"

struct cursor {
    struct text text;
    size_t offset;
};

static size_t skip_spaces(struct cursor *cursor)
{
    size_t start = cursor->offset;
    while (cursor->offset < cursor->text.length &&
           (cursor->text.bytes[cursor->offset] == ' ' || cursor->text.bytes[cursor->offset] == '\t')) {
        cursor->offset++;
    }
    return cursor->offset - start;
}

static bool take(struct cursor *cursor, const char *literal)
{
    struct text wanted = text_of(literal);
    if (!text_starts_with(text_from(cursor->text, cursor->offset), wanted)) {
        return false;
    }
    cursor->offset += wanted.length;
    return true;
}

static struct text take_identifier(struct cursor *cursor)
{
    size_t start = cursor->offset;
    cursor->offset += identifier_length(cursor->text, start);
    return text_slice(cursor->text, start, cursor->offset);
}

static struct text tested_by_defined(struct cursor *cursor)
{
    static const char *const words[] = {"if", "!", "defined"};
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        if (!take(cursor, words[i])) {
            return text_of("");
        }
        if (i + 1 < sizeof words / sizeof words[0]) {
            skip_spaces(cursor);
        }
    }
    size_t spaces = skip_spaces(cursor);
    if (!take(cursor, "(")) {
        return spaces > 0 ? take_identifier(cursor) : text_of("");
    }
    skip_spaces(cursor);
    struct text name = take_identifier(cursor);
    skip_spaces(cursor);
    return take(cursor, ")") ? name : text_of("");
}

static struct text tested_guard(struct text directive)
{
    struct cursor cursor = {directive, 0};
    struct text name = text_of("");
    if (take(&cursor, "ifndef")) {
        name = skip_spaces(&cursor) > 0 ? take_identifier(&cursor) : name;
    } else {
        name = tested_by_defined(&cursor);
    }
    return cursor.offset == directive.length ? name : text_of("");
}

static struct text defined_guard(struct text directive)
{
    struct cursor cursor = {directive, 0};
    if (!take(&cursor, "define") || skip_spaces(&cursor) == 0) {
        return text_of("");
    }
    struct text name = take_identifier(&cursor);
    return cursor.offset == directive.length || skip_spaces(&cursor) > 0 ? name : text_of("");
}

static bool fail_header(struct work work, struct text path, struct text reason)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "cscan: gate header ");
    buffer_add_text(&message, path);
    buffer_add_text(&message, reason);
    failure_clear(work.failure);
    return work_fail(work, "SystemExit", &message);
}

static struct text include_guard(struct arena *arena, const struct list *lines)
{
    const struct logical_line *items = lines->items;
    struct list directives = {NULL, 0, 0};
    for (size_t i = 0; i < lines->count && directives.count < 2; i++) {
        struct text body;
        if (directive_body(items[i].text, &body)) {
            list_add_text(arena, &directives, directive_normal(arena, body));
        }
    }
    if (directives.count < 2) {
        return text_of("");
    }
    struct text tested = tested_guard(list_text(&directives, 0));
    return text_equal(tested, defined_guard(list_text(&directives, 1))) ? tested : text_of("");
}

static struct gate_header *header_of_guard(struct names *names, struct gate_headers *headers, unsigned guard)
{
    if (id_map_add(names->arena, &headers->by_guard, guard, (unsigned)headers->headers.count)) {
        struct gate_header *fresh = list_add(names->arena, &headers->headers, sizeof *fresh);
        fresh->guard = guard;
    }
    struct gate_header *items = headers->headers.items;
    return &items[*id_map_value(&headers->by_guard, guard)];
}

static bool read_header(struct work work, struct names *names, struct text path, struct gate_headers *headers)
{
    struct text source;
    struct list lines = {NULL, 0, 0};
    if (!file_read(work.arena, path.bytes, &source, work.failure)) {
        return false;
    }
    if (!logical_lines(work, pytext_decode(work.arena, source), &lines)) {
        return fail_header(work, path, text_concat(work.arena, text_of(": "), work.failure->message));
    }
    struct text guard = include_guard(work.arena, &lines);
    if (guard.length == 0) {
        return fail_header(work, path,
                           text_of(" has no include guard (its first directives must be `#ifndef X`, `#define X`)"));
    }
    struct gate_header *header = header_of_guard(names, headers, names_add(names, guard));
    list_add_text(work.arena, &header->paths, layout_normpath(work.arena, path));
    header_names_in_lines(names, &lines, &header->names);
    header_late_names_in_lines(names, &lines, &header->late_names);
    return true;
}

bool gate_headers_read(struct work work, struct names *names, const struct list *paths, struct gate_headers *headers)
{
    for (size_t i = 0; i < paths->count; i++) {
        if (!read_header(work, names, list_text(paths, i), headers)) {
            return false;
        }
    }
    return true;
}

const struct gate_header *gate_headers_find(const struct gate_headers *headers, unsigned guard)
{
    const unsigned *index = id_map_value(&headers->by_guard, guard);
    const struct gate_header *items = headers->headers.items;
    return index == NULL ? NULL : &items[*index];
}

bool gate_header_is_at(const struct gate_header *header, struct text normal_path)
{
    for (size_t i = 0; i < header->paths.count; i++) {
        if (text_equal(list_text(&header->paths, i), normal_path)) {
            return true;
        }
    }
    return false;
}

static bool is_prefix_line(struct text line)
{
    bool letter = line.length >= 2 && line.bytes[0] != '_' && line.bytes[line.length - 1] == '_';
    return letter && identifier_length(line, 0) == line.length;
}

static bool fail_prefix(struct work work, const char *path, struct text line)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "cscan: ");
    buffer_add_string(&message, path);
    buffer_add_string(&message, ": not a reserved prefix: ");
    pyrepr_text(&message, line);
    return work_fail(work, "SystemExit", &message);
}

bool reserved_prefixes_read(struct work work, const char *path, struct list *prefixes)
{
    struct text source;
    if (!file_read(work.arena, path, &source, work.failure)) {
        return false;
    }
    struct list lines = pytext_splitlines(work.arena, pytext_decode(work.arena, source));
    for (size_t i = 0; i < lines.count; i++) {
        struct text line = list_text(&lines, i);
        if (!is_prefix_line(line)) {
            return fail_prefix(work, path, line);
        }
        list_add_text(work.arena, prefixes, line);
        list_add_text(work.arena, prefixes, pytext_upper_ascii(work.arena, line));
    }
    return true;
}
