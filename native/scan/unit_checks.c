#include "unit_checks.h"

#include "directives.h"
#include "file_io.h"
#include "layout_text.h"
#include "lexer.h"
#include "paths.h"
#include "pytext.h"

#include <string.h>

struct list include_names(struct unit_files *files, struct text include_text)
{
    struct arena *arena = files->work.arena;
    struct list names = {NULL, 0, 0};
    struct list lines = pytext_splitlines(arena, include_text);
    for (size_t i = 0; i < lines.count; i++) {
        struct text line = list_text(&lines, i);
        size_t dots = 0;
        while (dots < line.length && line.bytes[dots] == '.') {
            dots++;
        }
        if (dots == 0 || dots + 1 >= line.length || line.bytes[dots] != ' ') {
            continue;
        }
        const struct unit_file *file = unit_files_find(files, text_from(line, dots + 1));
        if (!file->system) {
            list_add_text(arena, &names, layout_normpath(arena, file->path));
        }
    }
    return names;
}

static bool fail_refused(struct work work, struct text shown, const struct refusal *refusal)
{
    struct buffer message;
    if (work.failure->raised) {
        return false;
    }
    buffer_start(&message, work.arena);
    buffer_add_text(&message, shown);
    buffer_add_byte(&message, ':');
    buffer_add_unsigned(&message, refusal->line);
    buffer_add_string(&message, ": ");
    buffer_add_string(&message, refusal->reason);
    buffer_add_string(&message, "; the scan refuses it (");
    buffer_add_string(&message, refusal->rule);
    buffer_add_byte(&message, ')');
    return work_fail(work, "ScanError", &message);
}

static void explain_lexing(struct unit_files *files, struct unit_file *file)
{
    struct work work = files->work;
    struct failure problem = *work.failure;
    struct text message = text_concat(work.arena, text_of(": "), problem.message);
    failure_clear(work.failure);
    struct text shown = unit_files_show(files, file);
    if (!work.failure->raised) {
        failure_raise(work.failure, "ScanError", text_concat(work.arena, shown, message));
    }
}

bool check_source(struct unit_files *files, struct unit_file *file, struct text data)
{
    struct arena scratch;
    struct list refusals = {NULL, 0, 0};
    arena_open(&scratch);
    struct work work = {&scratch, files->work.failure};
    if (!source_refusals(work, pytext_decode(&scratch, data), &refusals)) {
        explain_lexing(files, file);
    } else if (refusals.count > 0) {
        fail_refused(files->work, unit_files_show(files, file), refusals.items);
    }
    arena_close(&scratch);
    return !files->work.failure->raised;
}

bool check_read_files(struct unit_files *files, const struct text_set *paths)
{
    for (size_t i = 0; i < paths->count; i++) {
        struct unit_file *file = unit_files_find(files, paths->items[i]);
        if (!file->compiler && !unit_files_read(files, file)) {
            return false;
        }
        if (!file->system && !check_source(files, file, file->source.data)) {
            return false;
        }
    }
    return true;
}

bool check_declared_files(struct unit_files *files, const struct list *paths)
{
    struct text_set unique;
    text_set_build(files->work.arena, paths->items, paths->count, &unique);
    for (size_t i = 0; i < unique.count; i++) {
        struct arena scratch;
        struct text data;
        arena_open(&scratch);
        bool read = file_read(&scratch, unique.items[i].bytes, &data, files->work.failure);
        if (!read) {
            files->work.failure->message.bytes =
                arena_copy(files->work.arena, files->work.failure->message.bytes, files->work.failure->message.length);
        }
        bool accepted = read && check_source(files, unit_files_find(files, unique.items[i]), data);
        arena_close(&scratch);
        if (!accepted) {
            return false;
        }
    }
    return true;
}

static bool fail_blind(struct work work, struct text source_path, struct text reason)
{
    struct buffer message;
    failure_clear(work.failure);
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "no location of the dump names ");
    buffer_add_text(&message, source_path);
    buffer_add_string(&message, "; the scan would be blind (");
    buffer_add_text(&message, reason);
    buffer_add_byte(&message, ')');
    return work_fail(work, "ScanError", &message);
}

static size_t skip_blanks(struct text line, size_t offset)
{
    while (offset < line.length && (line.bytes[offset] == ' ' || line.bytes[offset] == '\t')) {
        offset++;
    }
    return offset;
}

static bool wrapped_name(struct text line, struct text *name)
{
    size_t offset = skip_blanks(line, 1);
    if (line.bytes[0] != '#' || !text_starts_with(text_from(line, offset), text_of("include"))) {
        return false;
    }
    offset = skip_blanks(line, offset + strlen("include"));
    if (offset + 2 >= line.length || line.bytes[offset] != '"') {
        return false;
    }
    size_t end = text_find(line, text_of("\""), offset + 1);
    *name = text_slice(line, offset + 1, end);
    return end + 1 == line.length && end > offset + 1;
}

static bool read_wrapper(struct work work, struct text source_path, struct list *lines)
{
    struct text data;
    struct list logical = {NULL, 0, 0};
    if (!file_read(work.arena, source_path.bytes, &data, work.failure)) {
        return false;
    }
    if (!logical_lines(work, pytext_decode(work.arena, data), &logical)) {
        struct text start = text_concat(work.arena, text_of("unterminated comment ("), work.failure->message);
        return fail_blind(work, source_path, text_concat(work.arena, start, text_of(")")));
    }
    const struct logical_line *items = logical.items;
    for (size_t i = 0; i < logical.count; i++) {
        struct list parts = pytext_splitlines(work.arena, items[i].text);
        for (size_t j = 0; j < parts.count; j++) {
            struct text line = pytext_strip(list_text(&parts, j));
            if (line.length > 0) {
                list_add_text(work.arena, lines, line);
            }
        }
    }
    return true;
}

static struct text_set located_paths(const struct unit_files *files)
{
    struct list paths = {NULL, 0, 0};
    struct text_set located;
    for (size_t i = 0; i < files->files.count; i++) {
        const struct unit_file *file = unit_files_at(files, i);
        if (file->located) {
            list_add_text(files->work.arena, &paths, layout_normpath(files->work.arena, file->path));
        }
    }
    text_set_build(files->work.arena, paths.items, paths.count, &located);
    return located;
}

static bool is_located(struct arena *arena, const struct list *located, struct text wanted)
{
    struct text below = text_concat(arena, text_of("/"), wanted);
    for (size_t i = 0; i < located->count; i++) {
        struct text name = list_text(located, i);
        if (text_equal(name, wanted) || text_ends_with(name, below)) {
            return true;
        }
    }
    return false;
}

static struct list read_and_located(const struct unit_files *files, const struct list *names)
{
    struct list both = {NULL, 0, 0};
    struct text_set located = located_paths(files);
    for (size_t i = 0; i < names->count; i++) {
        if (text_set_has(&located, list_text(names, i))) {
            list_add_text(files->work.arena, &both, list_text(names, i));
        }
    }
    return both;
}

static bool check_wrapped(struct unit_files *files, const struct included_text *included, const struct list *wanted)
{
    struct arena *arena = files->work.arena;
    struct list located = read_and_located(files, &included->names);
    for (size_t i = 0; i < wanted->count; i++) {
        if (!is_located(arena, &located, list_text(wanted, i))) {
            struct text start = text_concat(arena, text_of("the included "), list_text(wanted, i));
            return fail_blind(files->work, included->source_path, text_concat(arena, start, text_of(" produced no location")));
        }
    }
    return true;
}

bool check_wrapper(struct unit_files *files, const struct included_text *included)
{
    struct work work = files->work;
    struct list lines = {NULL, 0, 0};
    struct list wanted = {NULL, 0, 0};
    if (!read_wrapper(work, included->source_path, &lines)) {
        return false;
    }
    for (size_t i = 0; i < lines.count; i++) {
        struct text name;
        if (!wrapped_name(list_text(&lines, i), &name)) {
            return fail_blind(work, included->source_path, text_of("it is not only `#include \"...\"` lines"));
        }
        list_add_text(work.arena, &wanted, layout_normpath(work.arena, name));
    }
    if (wanted.count == 0) {
        return fail_blind(work, included->source_path, text_of("it is empty"));
    }
    return check_wrapped(files, included, &wanted);
}
