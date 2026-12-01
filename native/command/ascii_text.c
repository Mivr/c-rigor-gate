#include "ascii_text.h"

#include "buffer.h"
#include "encode_problem.h"

bool ascii_require(struct pyaccess access, struct text bytes)
{
    for (size_t i = 0; i < bytes.length; i++) {
        if (((unsigned char)bytes.bytes[i] & 0x80) != 0) {
            struct buffer message;
            buffer_start(&message, access.arena);
            buffer_add_string(&message, "'ascii' codec can't decode byte 0x");
            buffer_add_hex(&message, (unsigned char)bytes.bytes[i], 2);
            buffer_add_string(&message, " in position ");
            buffer_add_unsigned(&message, i);
            buffer_add_string(&message, ": ordinal not in range(128)");
            return pyaccess_raise(access, "UnicodeDecodeError", buffer_text(&message));
        }
    }
    return true;
}

struct text ascii_replaced(struct arena *arena, struct text bytes)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    for (size_t i = 0; i < bytes.length; i++) {
        unsigned char byte = (unsigned char)bytes.bytes[i];
        buffer_add_code_point(&out, byte < 0x80 ? byte : 0xFFFD);
    }
    return buffer_text(&out);
}

bool ascii_encodable(struct pyaccess access, struct text value)
{
    size_t start = 0;
    while (start < value.length && (unsigned char)value.bytes[start] < 0x80) {
        start++;
    }
    size_t end = start;
    while (end < value.length && (unsigned char)value.bytes[end] >= 0x80) {
        end++;
    }
    struct encode_problem problem = {"ascii", "ordinal not in range(128)", start, end};
    return start == value.length || encode_problem_raise(access.arena, value, problem, access.failure);
}
