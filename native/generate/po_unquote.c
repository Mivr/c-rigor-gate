#include "po_unquote.h"

#include "pytext.h"
#include "utf8.h"

static char escape_meaning(char letter)
{
    static const char letters[] = "\\\"nt";
    static const char meanings[] = "\\\"\n\t";
    for (size_t i = 0; letters[i] != '\0'; i++) {
        if (letters[i] == letter) {
            return meanings[i];
        }
    }
    return '\0';
}

static bool refuse_escape(struct work work, const struct po_place *place, struct text body, size_t offset)
{
    size_t length = 0;
    if (offset + 1 < body.length) {
        utf8_decode(body, offset + 1, &length);
    }
    return po_fail_showing(work, place, "unsupported escape ", text_slice(body, offset, offset + 1 + length));
}

static bool read_body(struct work work, const struct po_place *place, struct text body, struct buffer *out)
{
    for (size_t i = 0; i < body.length; i++) {
        char byte = body.bytes[i];
        if (byte == '"') {
            return po_fail_literal(work, place, "unescaped \" inside a string");
        }
        if (byte == '\\') {
            byte = i + 1 < body.length ? escape_meaning(body.bytes[i + 1]) : '\0';
            if (byte == '\0') {
                return refuse_escape(work, place, body, i);
            }
            i++;
        }
        buffer_add_byte(out, byte);
    }
    return true;
}

bool po_unquote(struct work work, const struct po_place *place, struct text token, struct buffer *out)
{
    if (token.length < 2 || token.bytes[0] != '"' || token.bytes[token.length - 1] != '"') {
        return po_fail_literal(work, place, "expected a quoted string");
    }
    return read_body(work, place, text_slice(token, 1, token.length - 1), out);
}
