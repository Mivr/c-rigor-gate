#include "normalise.h"

#include "item_work.h"
#include "json_files.h"
#include "json_write.h"
#include "pytext.h"

#include <signal.h>

enum { LINES_PER_ARENA = 1024 };

static const char normal_check_failure[] = "0 of 0 checks failed; first: (not stored)";

static bool is_digit(char byte)
{
    return byte >= '0' && byte <= '9';
}

static bool is_hexadecimal(char byte)
{
    char lower = (char)(byte | 0x20);
    return is_digit(byte) || (lower >= 'a' && lower <= 'f');
}

static size_t skip_digits(struct text value, size_t offset)
{
    while (offset < value.length && is_digit(value.bytes[offset])) {
        offset++;
    }
    return offset;
}

static bool take(struct text value, size_t *offset, const char *wanted)
{
    if (!text_starts_with(text_from(value, *offset), text_of(wanted))) {
        return false;
    }
    *offset += text_of(wanted).length;
    return true;
}

static bool take_number(struct text value, size_t *offset)
{
    size_t start = *offset;
    *offset = skip_digits(value, start);
    return *offset > start;
}

bool normalise_is_check_failure(struct text reason)
{
    size_t offset = 0;
    return take_number(reason, &offset) && take(reason, &offset, " of ") && take_number(reason, &offset) &&
           take(reason, &offset, " checks failed; first: ");
}

static size_t number_end(struct text value, size_t start)
{
    size_t end = start + 2;
    bool prefixed = end < value.length && value.bytes[start] == '0' && (value.bytes[start + 1] | 0x20) == 'x';
    if (!prefixed || !is_hexadecimal(value.bytes[end])) {
        return skip_digits(value, start);
    }
    while (end < value.length && is_hexadecimal(value.bytes[end])) {
        end++;
    }
    return end;
}

struct text normalise_reason(struct arena *arena, struct text reason)
{
    if (normalise_is_check_failure(reason)) {
        return text_of(normal_check_failure);
    }
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t offset = 0; offset < reason.length;) {
        size_t end = number_end(reason, offset);
        buffer_add_byte(&out, end > offset ? '#' : reason.bytes[offset]);
        offset = end > offset ? end : offset + 1;
    }
    return buffer_text(&out);
}

static void normalise_asserts(struct json_value *asserts)
{
    bool negative = asserts->digits.length > 0 ? asserts->digits.bytes[0] == '-' : asserts->integer < 0;
    if (!negative && (asserts->digits.length > 0 || asserts->integer > 1)) {
        asserts->digits = text_of("");
        asserts->integer = 1;
    }
}

static void normalise_result(struct arena *arena, struct json_value *result)
{
    struct json_value *asserts = json_get_literal(result, "asserts");
    if (json_get_literal(result, "id") == NULL || asserts == NULL || asserts->kind != JSON_INTEGER) {
        return;
    }
    normalise_asserts(asserts);
    struct json_value *reason = json_get_literal(result, "reason");
    if (reason != NULL && reason->kind == JSON_STRING) {
        reason->string = normalise_reason(arena, reason->string);
    }
}

static bool normalise_line(struct work work, struct text line, struct buffer *out)
{
    struct json_value *result = NULL;
    if (!json_parse_line(work, line, &result)) {
        return false;
    }
    if (result == NULL) {
        buffer_add_string(out, "!\n");
        return true;
    }
    normalise_result(work.arena, result);
    bool written = json_write_canonical(out, result, NULL);
    buffer_add_byte(out, '\n');
    return written;
}

static bool normalise_lines(struct work work, struct text *rest, struct buffer *out)
{
    struct arena scratch;
    struct work inner = item_work_open(work, &scratch);
    bool parsed = true;
    for (size_t line = 0; parsed && line < LINES_PER_ARENA && rest->length > 0; line++) {
        size_t length = text_find(*rest, text_of("\n"), 0);
        parsed = length == 0 || normalise_line(inner, text_slice(*rest, 0, length), out);
        *rest = text_from(*rest, length < rest->length ? length + 1 : length);
    }
    item_work_close(work, &scratch);
    return parsed;
}

bool normalise_results(struct work work, struct text results, struct text *normal)
{
    struct buffer out;
    buffer_start(&out, work.arena);
    struct text rest = results;
    while (rest.length > 0) {
        if (!normalise_lines(work, &rest, &out)) {
            return false;
        }
    }
    *normal = buffer_text(&out);
    return true;
}

long long normalise_status(int status, bool timed_out)
{
    if (timed_out) {
        return -SIGKILL;
    }
    return status == 0 || status == 1 ? status : -1;
}
