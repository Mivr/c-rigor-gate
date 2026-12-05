#include "utf8.h"

#include "buffer.h"

#include <stdint.h>
#include <string.h>

enum { SURROGATE_LEAD = 0xED, SURROGATE_SECOND = 0xA0, SURROGATE_LENGTH = 3 };

static const char invalid_start[] = "invalid start byte";
static const char invalid_continuation[] = "invalid continuation byte";
static const char unexpected_end[] = "unexpected end of data";

static unsigned char byte_at(struct text input, size_t offset)
{
    return (unsigned char)input.bytes[offset];
}

static size_t expected_length(unsigned char lead)
{
    if (lead < 0x80) {
        return 1;
    }
    if (lead < 0xC2 || lead > 0xF4) {
        return 0;
    }
    return lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
}

static bool second_byte_fits(unsigned char lead, unsigned char second)
{
    unsigned char low = 0x80;
    unsigned char high = 0xBF;
    if (lead == 0xE0) {
        low = 0xA0;
    } else if (lead == 0xED) {
        high = 0x9F;
    } else if (lead == 0xF0) {
        low = 0x90;
    } else if (lead == 0xF4) {
        high = 0x8F;
    }
    return second >= low && second <= high;
}

static bool continuation_fits(struct text input, size_t offset, size_t index)
{
    unsigned char current = byte_at(input, offset + index);
    if (index == 1) {
        return second_byte_fits(byte_at(input, offset), current);
    }
    return current >= 0x80 && current <= 0xBF;
}

static size_t check_sequence(struct text input, size_t offset, struct utf8_problem *problem)
{
    size_t needed = expected_length(byte_at(input, offset));
    problem->start = offset;
    problem->end = offset + 1;
    problem->reason = invalid_start;
    if (needed == 0) {
        return 0;
    }
    for (size_t index = 1; index < needed; index++) {
        problem->end = offset + index;
        problem->reason = offset + index >= input.length ? unexpected_end : invalid_continuation;
        if (offset + index >= input.length || !continuation_fits(input, offset, index)) {
            return 0;
        }
    }
    return needed;
}

static size_t skip_ascii(struct text input, size_t offset)
{
    static const uint64_t high_bits = 0x8080808080808080u;
    uint64_t word = 0;
    while (input.length - offset >= sizeof word) {
        memcpy(&word, input.bytes + offset, sizeof word);
        if ((word & high_bits) != 0) {
            break;
        }
        offset += sizeof word;
    }
    return offset;
}

bool utf8_find_problem(struct text input, struct utf8_problem *problem)
{
    size_t offset = skip_ascii(input, 0);
    while (offset < input.length) {
        size_t length = byte_at(input, offset) < 0x80 ? 1 : check_sequence(input, offset, problem);
        if (length == 0) {
            return true;
        }
        offset = length > 1 ? offset + length : skip_ascii(input, offset + length);
    }
    return false;
}

size_t utf8_valid_length(struct text input, size_t offset)
{
    struct utf8_problem ignored;
    return check_sequence(input, offset, &ignored);
}

size_t utf8_invalid_length(struct text input, size_t offset)
{
    struct utf8_problem problem;
    check_sequence(input, offset, &problem);
    return problem.end - offset;
}

unsigned long utf8_decode(struct text input, size_t offset, size_t *length)
{
    unsigned char lead = byte_at(input, offset);
    size_t needed = lead < 0xC0 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    if (offset + needed > input.length) {
        needed = 1;
    }
    static const unsigned char lead_masks[] = {0, 0x7F, 0x1F, 0x0F, 0x07};
    unsigned long code_point = lead & lead_masks[needed];
    for (size_t index = 1; index < needed; index++) {
        code_point = (code_point << 6) | (byte_at(input, offset + index) & 0x3Fu);
    }
    *length = needed;
    return code_point;
}

size_t utf8_encode(unsigned long code_point, char *out)
{
    if (code_point < 0x80) {
        out[0] = (char)code_point;
        return 1;
    }
    if (code_point < 0x800) {
        out[0] = (char)(0xC0 | (code_point >> 6));
        out[1] = (char)(0x80 | (code_point & 0x3F));
        return 2;
    }
    if (code_point < 0x10000) {
        out[0] = (char)(0xE0 | (code_point >> 12));
        out[1] = (char)(0x80 | ((code_point >> 6) & 0x3F));
        out[2] = (char)(0x80 | (code_point & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (code_point >> 18));
    out[1] = (char)(0x80 | ((code_point >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((code_point >> 6) & 0x3F));
    out[3] = (char)(0x80 | (code_point & 0x3F));
    return 4;
}

size_t utf8_count_code_points(struct text input, size_t end)
{
    size_t count = 0;
    for (size_t offset = 0; offset < end && offset < input.length; offset++) {
        if ((byte_at(input, offset) & 0xC0) != 0x80) {
            count++;
        }
    }
    return count;
}

bool utf8_require_valid(struct arena *arena, struct text input, struct failure *failure)
{
    struct utf8_problem problem;
    if (!utf8_find_problem(input, &problem)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, arena);
    if (problem.end - problem.start == 1) {
        buffer_add_string(&message, "'utf-8' codec can't decode byte 0x");
        buffer_add_hex(&message, byte_at(input, problem.start), 2);
        buffer_add_string(&message, " in position ");
    } else {
        buffer_add_string(&message, "'utf-8' codec can't decode bytes in position ");
        buffer_add_unsigned(&message, problem.start);
        buffer_add_byte(&message, '-');
        problem.start = problem.end - 1;
    }
    buffer_add_unsigned(&message, problem.start);
    buffer_add_string(&message, ": ");
    buffer_add_string(&message, problem.reason);
    return failure_raise(failure, "UnicodeDecodeError", buffer_text(&message));
}

static void add_surrogates(struct buffer *message, struct text input, size_t start, size_t end)
{
    size_t position = utf8_count_code_points(input, start);
    size_t length = 0;
    if (end - start > SURROGATE_LENGTH) {
        buffer_add_string(message, "characters in position ");
        buffer_add_unsigned(message, position);
        buffer_add_byte(message, '-');
        position += (end - start) / SURROGATE_LENGTH - 1;
    } else {
        buffer_add_string(message, "character '\\u");
        buffer_add_hex(message, utf8_decode(input, start, &length), 4);
        buffer_add_string(message, "' in position ");
    }
    buffer_add_unsigned(message, position);
}

bool utf8_require_encodable(struct arena *arena, struct text input, struct failure *failure)
{
    struct utf8_problem problem;
    if (input.length == 0 || memchr(input.bytes, SURROGATE_LEAD, input.length) == NULL || !utf8_find_problem(input, &problem)) {
        return true;
    }
    size_t end = problem.start;
    while (end < input.length && byte_at(input, end) == SURROGATE_LEAD && byte_at(input, end + 1) >= SURROGATE_SECOND) {
        end += SURROGATE_LENGTH;
    }
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "'utf-8' codec can't encode ");
    add_surrogates(&message, input, problem.start, end);
    buffer_add_string(&message, ": surrogates not allowed");
    return failure_raise(failure, "UnicodeEncodeError", buffer_text(&message));
}

bool utf8_is_python_space(unsigned long code_point)
{
    static const unsigned long singles[] = {0x85, 0xA0, 0x1680, 0x2028, 0x2029, 0x202F, 0x205F, 0x3000};
    bool space = (code_point >= 0x09 && code_point <= 0x0D) || (code_point >= 0x1C && code_point <= 0x20) ||
                 (code_point >= 0x2000 && code_point <= 0x200A);
    for (size_t i = 0; i < sizeof singles / sizeof singles[0]; i++) {
        space = space || singles[i] == code_point;
    }
    return space;
}
