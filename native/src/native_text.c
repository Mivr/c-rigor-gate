#include "native_text.h"

#include "encode_problem.h"
#include "utf8.h"

#include <stdio.h>
#include <string.h>

enum { SURROGATE_ESCAPE_BASE = 0xDC00, FIRST_SURROGATE = 0xD800, LAST_SURROGATE = 0xDFFF, FIRST_ESCAPE = 0xDC80, LAST_ESCAPE = 0xDCFF };
enum { SURROGATE_LEAD = 0xED, UTF8_CAPACITY = 4 };

struct text native_text_decode(struct arena *arena, const char *native)
{
    struct text input = text_of(native);
    struct utf8_problem problem;
    if (!utf8_find_problem(input, &problem)) {
        return input;
    }
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t offset = 0; offset < input.length;) {
        size_t length = utf8_valid_length(input, offset);
        if (length == 0) {
            char encoded[UTF8_CAPACITY];
            unsigned char byte = (unsigned char)input.bytes[offset];
            buffer_add(&out, encoded, utf8_encode(SURROGATE_ESCAPE_BASE + (unsigned long)byte, encoded));
            offset++;
        } else {
            buffer_add(&out, input.bytes + offset, length);
            offset += length;
        }
    }
    return buffer_text(&out);
}

static bool is_surrogate(unsigned long code_point)
{
    return code_point >= FIRST_SURROGATE && code_point <= LAST_SURROGATE;
}

static bool encode_surrogates(struct buffer *out, struct text text, size_t *offset, struct failure *failure)
{
    size_t end = *offset;
    size_t length = 1;
    bool escaped = true;
    for (unsigned long code_point = 0; end < text.length; end += length) {
        code_point = utf8_decode(text, end, &length);
        if (!is_surrogate(code_point)) {
            break;
        }
        escaped = escaped && code_point >= FIRST_ESCAPE && code_point <= LAST_ESCAPE;
    }
    if (!escaped) {
        struct encode_problem problem = {"utf-8", "surrogates not allowed", *offset, end};
        return encode_problem_raise(out->arena, text, problem, failure);
    }
    for (; *offset < end; *offset += length) {
        buffer_add_byte(out, (char)(unsigned char)(utf8_decode(text, *offset, &length) - SURROGATE_ESCAPE_BASE));
    }
    return true;
}

bool native_text_encode(struct arena *arena, struct text text, struct text *native, struct failure *failure)
{
    struct buffer out;
    buffer_start(&out, arena);
    size_t length = 1;
    for (size_t offset = 0; offset < text.length;) {
        if (!is_surrogate(utf8_decode(text, offset, &length))) {
            buffer_add(&out, text.bytes + offset, length);
            offset += length;
        } else if (!encode_surrogates(&out, text, &offset, failure)) {
            return false;
        }
    }
    *native = buffer_text(&out);
    return true;
}

void native_text_print_error(struct arena *arena, struct text line)
{
    if (line.length == 0 || memchr(line.bytes, SURROGATE_LEAD, line.length) == NULL) {
        fwrite(line.bytes, 1, line.length, stderr);
        return;
    }
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t offset = 0; offset < line.length;) {
        size_t length = 1;
        unsigned long code_point = utf8_decode(line, offset, &length);
        if (is_surrogate(code_point)) {
            buffer_add_string(&out, "\\u");
            buffer_add_hex(&out, code_point, 4);
        } else {
            buffer_add(&out, line.bytes + offset, length);
        }
        offset += length;
    }
    fwrite(buffer_text(&out).bytes, 1, out.length, stderr);
}
