#include "collector_marker.h"

#include "json_read_number.h"
#include "pytext.h"

enum { LINE_NUMBER_DIGITS = 18 };

struct text marker_file_name(struct arena *arena, const struct line_marker *marker)
{
    struct text quotes = text_replace_all(arena, marker->file, text_of("\\\""), text_of("\""));
    return text_replace_all(arena, quotes, text_of("\\\\"), text_of("\\"));
}

static bool read_number(struct work work, struct text digits, long long *line)
{
    *line = 0;
    size_t start = 0;
    while (start < digits.length && digits.bytes[start] == '0') {
        start++;
    }
    if (digits.length - start > LINE_NUMBER_DIGITS) {
        struct buffer message;
        buffer_start(&message, work.arena);
        buffer_add_string(&message, "a line marker whose line number is out of range: ");
        buffer_add_text(&message, digits);
        return json_integer_digits_fit(work.arena, digits, work.failure) && work_fail(work, "ValueError", &message);
    }
    for (size_t i = start; i < digits.length; i++) {
        *line = *line * 10 + (digits.bytes[i] - '0');
    }
    return true;
}

static bool has_flag(struct text flags, const char *flag)
{
    size_t start = text_find(flags, text_of(flag), 0);
    size_t end = start + text_of(flag).length;
    while (start < flags.length) {
        if (end == flags.length || flags.bytes[end] == ' ') {
            return true;
        }
        start = text_find(flags, text_of(flag), start + 1);
        end = start + text_of(flag).length;
    }
    return false;
}

static bool add_at_current(struct collector *collector, struct list *facts, struct text name, long long line)
{
    if (!scanned_files_show(&collector->files, collector->current)) {
        return false;
    }
    struct place place = {collector->current->shown, line};
    fact_add(collector->work.arena, facts, name, place);
    return true;
}

static struct text header_fact(struct collector *collector, const struct scanned_file *file)
{
    struct arena *arena = collector->work.arena;
    struct text relative = path_below_first_root(arena, collector->files.rules, file->path);
    struct buffer name;
    buffer_start(&name, arena);
    buffer_add_string(&name, "#include <");
    buffer_add_text(&name, relative.bytes == NULL ? file->shown : relative);
    buffer_add_byte(&name, '>');
    return buffer_text(&name);
}

static bool note_system_include(struct collector *collector, const struct scanned_file *file)
{
    struct text relative;
    if (collector->current->system || collector->current->gate ||
        !path_below_deepest_root(collector->work.arena, collector->files.rules, file->path, &relative)) {
        return true;
    }
    return add_at_current(collector, &collector->system_includes, relative, collector->number);
}

static bool note_entering(struct collector *collector, struct scanned_file *file)
{
    if (file->compiler) {
        return true;
    }
    if (file->system) {
        struct entered_header *entered = list_add(collector->work.arena, &collector->entered, sizeof *entered);
        entered->macro_count = collector->macros.count;
        entered->file = file;
    }
    if (!note_system_include(collector, file)) {
        return false;
    }
    if (collector->brace_depth <= 0 || !file->system || collector->current->system) {
        return true;
    }
    return scanned_files_show(&collector->files, file) &&
           add_at_current(collector, &collector->identifiers, header_fact(collector, file), collector->number);
}

static bool enter(struct collector *collector, struct scanned_file *file)
{
    if (!note_entering(collector, file)) {
        return false;
    }
    struct scanned_file **item = list_add(collector->work.arena, &collector->stack, sizeof *item);
    *item = collector->current;
    collector->current = file;
    return true;
}

static bool leave(struct collector *collector, const struct scanned_file *file)
{
    struct scanned_file *const *stack = collector->stack.items;
    size_t count = collector->stack.count;
    if (count == 0 || stack[count - 1] != file) {
        return false;
    }
    collector->current = stack[count - 1];
    collector->stack.count--;
    return true;
}

static bool note_line_directive(struct collector *collector, struct text name)
{
    return add_at_current(collector, &collector->line_directives, name, collector->number + 1);
}

static bool follow(struct collector *collector, struct scanned_file *file, struct text flags, long long line)
{
    if (collector->current == NULL) {
        collector->current = file;
    } else if (has_flag(flags, " 1")) {
        if (!enter(collector, file)) {
            return false;
        }
    } else if (has_flag(flags, " 2")) {
        if (!leave(collector, file)) {
            return note_line_directive(collector, file->path);
        }
    } else if (flags.length == 0 && (file != collector->current || line <= collector->number) &&
               !note_line_directive(collector, file->path)) {
        return false;
    }
    collector->number = line - 1;
    return true;
}

bool collector_read_marker(struct collector *collector, const struct line_marker *marker)
{
    long long line = 0;
    if (!read_number(collector->work, marker->digits, &line)) {
        return false;
    }
    struct text name = marker_file_name(collector->work.arena, marker);
    return follow(collector, scanned_files_find(&collector->files, name), marker->flags, line);
}
