#include "compile_mutant.h"

#include "json_files.h"
#include "latin1.h"
#include "layout_text.h"
#include "native_text.h"
#include "output_file.h"
#include "process.h"
#include "pytext.h"
#include "tool_error.h"
#include "utf8.h"

#include <limits.h>
#include <stdio.h>

enum { DETAIL_CHARACTERS = 600 };

struct replaced {
    struct text original;
    struct text replacement;
    struct text before;
    struct text after;
};

static long long offset_of(const struct json_value *value)
{
    if (value->digits.length > 0) {
        return value->digits.bytes[0] == '-' ? LLONG_MIN : LLONG_MAX;
    }
    return value->kind == JSON_TRUE ? 1 : value->integer;
}

static bool slice_bound(struct work work, const struct json_value *value, size_t length, size_t *bound)
{
    if (value->kind == JSON_NULL) {
        return true;
    }
    if (value->kind != JSON_INTEGER && value->kind != JSON_TRUE && value->kind != JSON_FALSE) {
        return work_fail_literal(work, "TypeError", "slice indices must be integers or None or have an __index__ method");
    }
    long long offset = offset_of(value);
    offset += offset < 0 ? (long long)length : 0;
    *bound = offset < 0 ? 0 : (size_t)offset < length ? (size_t)offset : length;
    return true;
}

static bool add_offset(struct work work, struct buffer *message, const struct json_value *value)
{
    if (value->kind == JSON_NULL) {
        return pyaccess_raise_typed(json_access(work), "%d format: a real number is required, not ", value, "");
    }
    if (value->digits.length > 0) {
        buffer_add_text(message, value->digits);
    } else {
        buffer_add_signed(message, offset_of(value));
    }
    return true;
}

static bool refuse_stale(struct work work, const struct json_value *begin, const struct json_value *end)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "tool.py: the source no longer matches the mutant list at [");
    if (!add_offset(work, &message, begin)) {
        return false;
    }
    buffer_add_string(&message, ", ");
    if (!add_offset(work, &message, end)) {
        return false;
    }
    buffer_add_byte(&message, ')');
    return tool_exit(work, &message);
}

static bool read_bytes(struct work work, const struct json_value *spec, const char *key, struct text *bytes)
{
    struct json_value *value = NULL;
    if (!pyaccess_key(json_access(work), spec, key, &value)) {
        return false;
    }
    if (value->kind != JSON_STRING) {
        return pyaccess_no_attribute(json_access(work), value, "encode");
    }
    return latin1_encode(work, value->string, bytes);
}

static bool read_replaced(struct work work, const struct json_value *spec, struct text data, struct replaced *replaced)
{
    struct json_value *begin = NULL;
    struct json_value *end = NULL;
    if (!pyaccess_key(json_access(work), spec, "begin", &begin) || !pyaccess_key(json_access(work), spec, "end", &end)) {
        return false;
    }
    size_t first = 0;
    size_t last = data.length;
    if (!slice_bound(work, begin, data.length, &first) || !slice_bound(work, end, data.length, &last) ||
        !read_bytes(work, spec, "original", &replaced->original)) {
        return false;
    }
    if (!text_equal(text_slice(data, first, last > first ? last : first), replaced->original)) {
        return refuse_stale(work, begin, end);
    }
    replaced->before = text_slice(data, 0, begin->kind == JSON_NULL ? data.length : first);
    replaced->after = text_from(data, end->kind == JSON_NULL ? 0 : last);
    return read_bytes(work, spec, "replacement", &replaced->replacement);
}

static bool write_mutated(struct work work, const struct compilation *compilation, const struct replaced *replaced)
{
    struct buffer mutated;
    buffer_start(&mutated, work.arena);
    buffer_add_text(&mutated, replaced->before);
    buffer_add_text(&mutated, replaced->replacement);
    buffer_add_text(&mutated, replaced->after);
    return output_file_write(work.arena, compilation->mutated_source, buffer_text(&mutated), work.failure);
}

static size_t escape_length(struct text value, size_t offset)
{
    if (!text_starts_with(text_from(value, offset), text_of("\x1b["))) {
        return 0;
    }
    size_t end = offset + 2;
    while (end < value.length && ((value.bytes[end] >= '0' && value.bytes[end] <= '9') || value.bytes[end] == ';')) {
        end++;
    }
    return end < value.length && value.bytes[end] == 'm' ? end + 1 - offset : 0;
}

static struct text without_escapes(struct arena *arena, struct text value)
{
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t offset = 0; offset < value.length;) {
        size_t next = text_find(value, text_of("\x1b"), offset);
        buffer_add(&out, value.bytes + offset, next - offset);
        size_t skipped = next < value.length ? escape_length(value, next) : 0;
        if (next < value.length && skipped == 0) {
            buffer_add_byte(&out, value.bytes[next]);
            skipped = 1;
        }
        offset = next + skipped;
    }
    return buffer_text(&out);
}

static struct text first_characters(struct text value, size_t count)
{
    size_t end = 0;
    for (size_t i = 0; i < count && end < value.length; i++) {
        size_t length = 1;
        utf8_decode(value, end, &length);
        end += length;
    }
    return text_slice(value, 0, end);
}

static struct json_value *unviable(struct arena *arena, const struct compilation *compilation, struct text errors)
{
    struct text source = native_text_decode(arena, compilation->mutated_source);
    struct text detail = without_escapes(arena, pytext_decode(arena, errors));
    detail = text_replace_all(arena, detail, text_concat(arena, layout_dirname(source), text_of("/")), text_of(""));
    struct json_value *record = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, record, "status", json_literal(arena, "unviable"));
    json_put_literal(arena, record, "hash", json_literal(arena, ""));
    json_put_literal(arena, record, "detail", json_string(arena, first_characters(detail, DETAIL_CHARACTERS)));
    return record;
}

static bool run_compiler(struct work work, const struct compilation *compilation, struct finished_process *finished)
{
    const char *const added[] = {"-c", compilation->mutated_source, "-o", compilation->object};
    struct list command = {NULL, 0, 0};
    for (size_t i = 0; i < compilation->command->count; i++) {
        list_add_text(work.arena, &command, list_text(compilation->command, i));
    }
    for (size_t i = 0; i < sizeof added / sizeof added[0]; i++) {
        list_add_text(work.arena, &command, text_of(added[i]));
    }
    return process_run(work, &command, finished);
}

static bool record_rejection(struct work work, const struct compilation *compilation, const struct finished_process *finished)
{
    if (finished->return_code < 0 || finished->return_code > 1 || compilation->strict) {
        fwrite(finished->errors.bytes, 1, finished->errors.length, stderr);
        return tool_exit_status(work, "tool.py: the compiler failed with status ", finished->return_code);
    }
    return output_file_write(work.arena, compilation->object, text_of(""), work.failure) &&
           json_file_write(work, compilation->record, unviable(work.arena, compilation, finished->errors));
}

bool compile_finish(struct work work, const struct compilation *compilation, const struct finished_process *finished)
{
    if (finished->return_code != 0) {
        return record_rejection(work, compilation, finished);
    }
    const struct json_value *record = json_file_hash(work, compilation->object);
    return record != NULL && json_file_write(work, compilation->record, record);
}

bool compile_mutant(struct work work, const struct json_value *spec, const struct compilation *compilation)
{
    struct replaced replaced;
    struct finished_process finished;
    if (!read_replaced(work, spec, compilation->data, &replaced) || !write_mutated(work, compilation, &replaced) ||
        !run_compiler(work, compilation, &finished)) {
        return false;
    }
    return compile_finish(work, compilation, &finished);
}
