#include "pytoken_state.h"

enum { PY_NUMBER_BAD = -2, PY_MAX_INT_DIGITS = 4300 };

static bool is_digit(int character)
{
    return character >= '0' && character <= '9';
}

static bool is_hex_digit(int character)
{
    return is_digit(character) || (character >= 'a' && character <= 'f') || (character >= 'A' && character <= 'F');
}

static bool is_radix_digit(int character, int radix)
{
    return radix == 16 ? is_hex_digit(character) : character >= '0' && character < '0' + radix;
}

static bool lookahead(struct py_tokenizer *tokenizer, const char *rest)
{
    size_t matched = 0;
    int character = py_next_char(tokenizer);
    while (rest[matched] != '\0' && character == rest[matched]) {
        matched++;
        character = py_next_char(tokenizer);
    }
    bool found = rest[matched] == '\0' && !py_is_identifier_char(character);
    py_back(tokenizer, character);
    while (matched > 0) {
        py_back(tokenizer, rest[--matched]);
    }
    return found;
}

static bool keyword_follows(struct py_tokenizer *tokenizer, int character)
{
    static const char *const rests[] = {"nd", "lse", "or", "r", "ot"};
    static const char starts[] = "aefon";
    if (character == 'i') {
        int second = py_next_char(tokenizer);
        py_back(tokenizer, second);
        return second == 'f' || second == 'n' || second == 's';
    }
    for (size_t i = 0; i < sizeof rests / sizeof rests[0]; i++) {
        if (character == starts[i]) {
            return lookahead(tokenizer, rests[i]);
        }
    }
    return false;
}

static bool number_ends(struct py_tokenizer *tokenizer, int character)
{
    if (keyword_follows(tokenizer, character)) {
        return true;
    }
    return !(character >= 0 && character < 128 && py_is_identifier_char(character));
}

static enum py_step emit_number(struct py_tokenizer *tokenizer, int character, enum py_number_kind kind)
{
    py_back(tokenizer, character);
    py_emit(tokenizer, PY_TOKEN_NUMBER, tokenizer->start, tokenizer->cursor);
    tokenizer->tokens[tokenizer->count - 1].number = kind;
    return PY_STEP_TOKEN;
}

static enum py_step finish_number(struct py_tokenizer *tokenizer, int character, enum py_number_kind kind)
{
    return number_ends(tokenizer, character) ? emit_number(tokenizer, character, kind) : PY_STEP_ERROR;
}

static int decimal_tail(struct py_tokenizer *tokenizer)
{
    for (;;) {
        int character = py_next_char(tokenizer);
        while (is_digit(character)) {
            character = py_next_char(tokenizer);
        }
        if (character != '_') {
            return character;
        }
        character = py_next_char(tokenizer);
        if (!is_digit(character)) {
            return PY_NUMBER_BAD;
        }
    }
}

static enum py_step imaginary(struct py_tokenizer *tokenizer)
{
    return finish_number(tokenizer, py_next_char(tokenizer), PY_NUMBER_COMPLEX);
}

static enum py_step exponent(struct py_tokenizer *tokenizer, int letter, enum py_number_kind kind)
{
    int character = py_next_char(tokenizer);
    if (character == '+' || character == '-') {
        character = py_next_char(tokenizer);
        if (!is_digit(character)) {
            return PY_STEP_ERROR;
        }
    } else if (!is_digit(character)) {
        py_back(tokenizer, character);
        return number_ends(tokenizer, letter) ? emit_number(tokenizer, letter, kind) : PY_STEP_ERROR;
    }
    character = decimal_tail(tokenizer);
    if (character == PY_NUMBER_BAD) {
        return PY_STEP_ERROR;
    }
    if (character == 'j' || character == 'J') {
        return imaginary(tokenizer);
    }
    return finish_number(tokenizer, character, PY_NUMBER_FLOAT);
}

static enum py_step after_mantissa(struct py_tokenizer *tokenizer, int character, enum py_number_kind kind)
{
    if (character == 'e' || character == 'E') {
        return exponent(tokenizer, character, kind);
    }
    if (character == 'j' || character == 'J') {
        return imaginary(tokenizer);
    }
    return finish_number(tokenizer, character, kind);
}

enum py_step py_fraction_token(struct py_tokenizer *tokenizer, int character)
{
    if (is_digit(character)) {
        character = decimal_tail(tokenizer);
        if (character == PY_NUMBER_BAD) {
            return PY_STEP_ERROR;
        }
    }
    return after_mantissa(tokenizer, character, PY_NUMBER_FLOAT);
}

static bool too_many_digits(const struct py_tokenizer *tokenizer, int character)
{
    size_t end = tokenizer->cursor - (character == -1 ? 0 : 1);
    size_t digits = 0;
    for (size_t i = tokenizer->start; i < end; i++) {
        digits += tokenizer->source.bytes[i] != '_';
    }
    return digits > PY_MAX_INT_DIGITS;
}

static enum py_step decimal_number(struct py_tokenizer *tokenizer, int character)
{
    if (character == PY_NUMBER_BAD) {
        return PY_STEP_ERROR;
    }
    if (character == '.') {
        return py_fraction_token(tokenizer, py_next_char(tokenizer));
    }
    bool integer = character != 'e' && character != 'E' && character != 'j' && character != 'J';
    if (integer && too_many_digits(tokenizer, character)) {
        return PY_STEP_ERROR;
    }
    return after_mantissa(tokenizer, character, PY_NUMBER_INT);
}

static enum py_step radix_number(struct py_tokenizer *tokenizer, int radix)
{
    int character = py_next_char(tokenizer);
    do {
        if (character == '_') {
            character = py_next_char(tokenizer);
        }
        if (!is_radix_digit(character, radix)) {
            return PY_STEP_ERROR;
        }
        do {
            character = py_next_char(tokenizer);
        } while (is_radix_digit(character, radix));
    } while (character == '_');
    if (radix != 16 && is_digit(character)) {
        return PY_STEP_ERROR;
    }
    return finish_number(tokenizer, character, PY_NUMBER_INT);
}

static int skip_zeros(struct py_tokenizer *tokenizer, int character)
{
    for (;;) {
        if (character == '_') {
            character = py_next_char(tokenizer);
            if (!is_digit(character)) {
                return PY_NUMBER_BAD;
            }
        }
        if (character != '0') {
            return character;
        }
        character = py_next_char(tokenizer);
    }
}

static enum py_step zero_number(struct py_tokenizer *tokenizer, int character)
{
    bool nonzero = false;
    character = skip_zeros(tokenizer, character);
    if (is_digit(character)) {
        nonzero = true;
        character = decimal_tail(tokenizer);
    }
    if (character == PY_NUMBER_BAD) {
        return PY_STEP_ERROR;
    }
    if (character == '.' || character == 'e' || character == 'E' || character == 'j' || character == 'J') {
        return decimal_number(tokenizer, character);
    }
    return nonzero ? PY_STEP_ERROR : finish_number(tokenizer, character, PY_NUMBER_INT);
}

enum py_step py_number_token(struct py_tokenizer *tokenizer, int character)
{
    if (character != '0') {
        return decimal_number(tokenizer, decimal_tail(tokenizer));
    }
    character = py_next_char(tokenizer);
    if (character == 'x' || character == 'X') {
        return radix_number(tokenizer, 16);
    }
    if (character == 'o' || character == 'O') {
        return radix_number(tokenizer, 8);
    }
    if (character == 'b' || character == 'B') {
        return radix_number(tokenizer, 2);
    }
    return zero_number(tokenizer, character);
}
