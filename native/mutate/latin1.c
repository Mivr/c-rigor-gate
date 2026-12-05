#include "latin1.h"

#include "encode_error.h"
#include "utf8.h"

enum { ENCODED_LENGTH = 4 };

static const struct codec latin1 = {"latin-1", 256};

static bool is_ascii(struct text value)
{
    unsigned char seen = 0;
    for (size_t i = 0; i < value.length; i++) {
        seen |= (unsigned char)value.bytes[i];
    }
    return seen < 0x80;
}

struct text latin1_decode(struct arena *arena, struct text bytes)
{
    if (is_ascii(bytes)) {
        return bytes;
    }
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < bytes.length; i++) {
        char encoded[ENCODED_LENGTH];
        buffer_add(&out, encoded, utf8_encode((unsigned char)bytes.bytes[i], encoded));
    }
    return buffer_text(&out);
}

bool latin1_encode(struct work work, struct text value, struct text *bytes)
{
    *bytes = value;
    if (is_ascii(value)) {
        return true;
    }
    struct buffer out;
    buffer_start(&out, work.arena);
    for (size_t offset = 0; offset < value.length;) {
        size_t length = 1;
        unsigned long code_point = utf8_decode(value, offset, &length);
        if (code_point >= latin1.limit) {
            return encode_error_refuse(work.arena, latin1, value, work.failure);
        }
        buffer_add_byte(&out, (char)(unsigned char)code_point);
        offset += length;
    }
    *bytes = buffer_text(&out);
    return true;
}
