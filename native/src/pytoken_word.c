#include "pytoken_state.h"

#include "unicode_normal.h"
#include "utf8.h"

#include <string.h>

static const char *const keywords[] = {"False", "None", "True", "and", "as", "assert", "async", "await", "break", "class",
                                       "continue", "def", "del", "elif", "else", "except", "finally", "for", "from",
                                       "global", "if", "import", "in", "is", "lambda", "nonlocal", "not", "or", "pass",
                                       "raise", "return", "try", "while", "with", "yield"};

bool py_is_identifier_start(int character)
{
    return (character >= 'a' && character <= 'z') || (character >= 'A' && character <= 'Z') || character == '_' ||
           character >= 128;
}

bool py_is_identifier_char(int character)
{
    return py_is_identifier_start(character) || (character >= '0' && character <= '9');
}

enum { PREFIX_BYTES = 1, PREFIX_UNICODE = 2, PREFIX_RAW = 4, PREFIX_FORMAT = 8 };

static bool take_prefix(unsigned *prefix, int character)
{
    static const char letters[] = "burf";
    static const unsigned flags[] = {PREFIX_BYTES, PREFIX_UNICODE, PREFIX_RAW, PREFIX_FORMAT};
    static const unsigned blocking[] = {PREFIX_BYTES | PREFIX_UNICODE | PREFIX_FORMAT,
                                        PREFIX_BYTES | PREFIX_UNICODE | PREFIX_RAW | PREFIX_FORMAT, PREFIX_RAW | PREFIX_UNICODE,
                                        PREFIX_FORMAT | PREFIX_BYTES | PREFIX_UNICODE};
    int lower = character >= 'A' && character <= 'Z' ? character - 'A' + 'a' : character;
    for (size_t i = 0; i < 4; i++) {
        if (lower == letters[i] && (*prefix & blocking[i]) == 0) {
            *prefix |= flags[i];
            return true;
        }
    }
    return false;
}

static bool is_keyword(struct text name)
{
    for (size_t i = 0; i < sizeof keywords / sizeof keywords[0]; i++) {
        if (text_is(name, keywords[i])) {
            return true;
        }
    }
    return false;
}

static struct code_points decode_points(struct arena *arena, struct text text)
{
    struct code_points points;
    points.items = arena_allocate(arena, (text.length + 1) * sizeof *points.items);
    points.count = 0;
    size_t offset = 0;
    while (offset < text.length) {
        size_t length = 1;
        points.items[points.count++] = utf8_decode(text, offset, &length);
        offset += length;
    }
    return points;
}

static struct text encode_points(struct arena *arena, struct code_points points)
{
    char *out = arena_allocate(arena, points.count * 4 + 1);
    size_t length = 0;
    for (size_t i = 0; i < points.count; i++) {
        length += utf8_encode(points.items[i], out + length);
    }
    struct text encoded = {out, length};
    return encoded;
}

static bool is_ascii(struct text text)
{
    for (size_t i = 0; i < text.length; i++) {
        if ((unsigned char)text.bytes[i] >= 128) {
            return false;
        }
    }
    return true;
}

bool py_identifier_name(struct py_tokenizer *tokenizer, struct py_token *token)
{
    token->name = token->text;
    if (is_ascii(token->text)) {
        token->keyword = is_keyword(token->text);
        return true;
    }
    struct code_points points = decode_points(tokenizer->arena, token->text);
    if (!unicode_is_xid_start(points.items[0])) {
        return false;
    }
    for (size_t i = 1; i < points.count; i++) {
        if (!unicode_is_xid_continue(points.items[i])) {
            return false;
        }
    }
    token->name = encode_points(tokenizer->arena, unicode_normalize(tokenizer->arena, points, true));
    return true;
}

enum py_step py_word_token(struct py_tokenizer *tokenizer, int character)
{
    unsigned prefix = 0;
    while (take_prefix(&prefix, character)) {
        character = py_next_char(tokenizer);
        if (character == '"' || character == '\'') {
            return (prefix & PREFIX_FORMAT) != 0 ? py_fstring_start(tokenizer, character) : py_string_token(tokenizer, character);
        }
    }
    while (py_is_identifier_char(character)) {
        character = py_next_char(tokenizer);
    }
    py_back(tokenizer, character);
    py_emit(tokenizer, PY_TOKEN_NAME, tokenizer->start, tokenizer->cursor);
    return py_identifier_name(tokenizer, &tokenizer->tokens[tokenizer->count - 1]) ? PY_STEP_TOKEN : PY_STEP_ERROR;
}

static int quote_size(struct py_tokenizer *tokenizer, int quote, int *end_size)
{
    int character = py_next_char(tokenizer);
    int size = 1;
    if (character == quote) {
        character = py_next_char(tokenizer);
        if (character == quote) {
            size = 3;
        } else {
            *end_size = 1;
        }
    }
    if (character != quote) {
        py_back(tokenizer, character);
    }
    return size;
}

enum py_step py_string_token(struct py_tokenizer *tokenizer, int quote)
{
    int end_size = 0;
    int size = quote_size(tokenizer, quote, &end_size);
    while (end_size != size) {
        int character = py_next_char(tokenizer);
        if (character == -1 || (size == 1 && character == '\n')) {
            return PY_STEP_ERROR;
        }
        if (character == quote) {
            end_size++;
        } else {
            end_size = 0;
            if (character == '\\') {
                py_next_char(tokenizer);
            }
        }
    }
    py_emit(tokenizer, PY_TOKEN_STRING, tokenizer->start, tokenizer->cursor);
    return PY_STEP_TOKEN;
}

static bool raw_prefix(struct py_tokenizer *tokenizer)
{
    char first = tokenizer->source.bytes[tokenizer->start];
    if (first == 'f' || first == 'F') {
        char second = tokenizer->source.bytes[tokenizer->start + 1];
        return second == 'r' || second == 'R';
    }
    return true;
}

static enum py_step push_fstring(struct py_tokenizer *tokenizer, int quote, int size)
{
    if (tokenizer->mode_index + 1 >= PY_MAX_FSTRING_LEVEL) {
        return PY_STEP_ERROR;
    }
    py_emit(tokenizer, PY_TOKEN_FSTRING_START, tokenizer->start, tokenizer->cursor);
    struct py_mode *mode = &tokenizer->modes[++tokenizer->mode_index];
    memset(mode, 0, sizeof *mode);
    mode->fstring = true;
    mode->raw = raw_prefix(tokenizer);
    mode->quote = quote;
    mode->quote_size = size;
    mode->expression_depth = -1;
    tokenizer->tokens[tokenizer->count - 1].raw_fstring = mode->raw;
    return PY_STEP_TOKEN;
}

enum py_step py_fstring_start(struct py_tokenizer *tokenizer, int quote)
{
    int size = 1;
    int after = py_next_char(tokenizer);
    if (after == quote) {
        int third = py_next_char(tokenizer);
        if (third == quote) {
            size = 3;
        } else {
            py_back(tokenizer, third);
            py_back(tokenizer, after);
        }
    }
    if (after != quote) {
        py_back(tokenizer, after);
    }
    return push_fstring(tokenizer, quote, size);
}
