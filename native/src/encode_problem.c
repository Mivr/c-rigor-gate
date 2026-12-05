#include "encode_problem.h"

#include "buffer.h"
#include "utf8.h"

static void add_one_character(struct buffer *message, unsigned long code_point)
{
    buffer_add_string(message, " codec can't encode character '");
    buffer_add_string(message, code_point <= 0xFF ? "\\x" : code_point <= 0xFFFF ? "\\u" : "\\U");
    buffer_add_hex(message, code_point, code_point <= 0xFF ? 2 : code_point <= 0xFFFF ? 4 : 8);
    buffer_add_string(message, "' in position ");
}

bool encode_problem_raise(struct arena *arena, struct text text, struct encode_problem problem, struct failure *failure)
{
    size_t first = utf8_count_code_points(text, problem.start);
    size_t last = utf8_count_code_points(text, problem.end) - 1;
    size_t length = 1;
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_byte(&message, '\'');
    buffer_add_string(&message, problem.codec);
    buffer_add_byte(&message, '\'');
    if (first == last) {
        add_one_character(&message, utf8_decode(text, problem.start, &length));
    } else {
        buffer_add_string(&message, " codec can't encode characters in position ");
        buffer_add_unsigned(&message, first);
        buffer_add_byte(&message, '-');
    }
    buffer_add_unsigned(&message, last);
    buffer_add_string(&message, ": ");
    buffer_add_string(&message, problem.reason);
    return failure_raise(failure, "UnicodeEncodeError", buffer_text(&message));
}
