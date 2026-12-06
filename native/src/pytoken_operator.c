#include "pytoken_state.h"

#include <string.h>

static const char *const two_character_operators[] = {"!=", "%=", "&=", "**", "*=", "+=", "-=", "->", "//", "/=", ":=",
                                                      "<<", "<=", "<>", "==", ">=", ">>", "@=", "^=", "|="};
static const char *const three_character_operators[] = {"**=", "//=", "<<=", ">>="};

static bool listed(const char *const *list, size_t count, const char *candidate)
{
    for (size_t i = 0; i < count; i++) {
        if (strcmp(list[i], candidate) == 0) {
            return true;
        }
    }
    return false;
}

static enum py_step emit_operator(struct py_tokenizer *tokenizer)
{
    py_emit(tokenizer, PY_TOKEN_OPERATOR, tokenizer->start, tokenizer->cursor);
    return PY_STEP_TOKEN;
}

static bool multi_character(struct py_tokenizer *tokenizer, int character)
{
    int second = py_next_char(tokenizer);
    char pair[3] = {(char)character, (char)second, '\0'};
    if (second == -1 || !listed(two_character_operators, sizeof two_character_operators / sizeof two_character_operators[0], pair)) {
        py_back(tokenizer, second);
        return false;
    }
    int third = py_next_char(tokenizer);
    char triple[4] = {(char)character, (char)second, (char)third, '\0'};
    if (third == -1 || !listed(three_character_operators, sizeof three_character_operators / sizeof three_character_operators[0], triple)) {
        py_back(tokenizer, third);
    }
    return true;
}

static bool fstring_punctuation(struct py_tokenizer *tokenizer, int character, bool *done)
{
    struct py_mode *mode = py_mode(tokenizer);
    *done = false;
    if (!py_inside_fstring(tokenizer) || mode->expression_depth < 0) {
        return true;
    }
    int cursor = mode->curly_depth - (character != '{');
    if (character == ':' && cursor == mode->expression_depth) {
        mode->regular = false;
        mode->expression_ended = true;
        *done = true;
    }
    return true;
}

static bool open_bracket(struct py_tokenizer *tokenizer, int character)
{
    if (tokenizer->level >= PY_NESTING_LIMIT) {
        tokenizer->deep_line = tokenizer->line;
        return false;
    }
    tokenizer->parens[tokenizer->level++] = (char)character;
    if (py_inside_fstring(tokenizer)) {
        py_mode(tokenizer)->curly_depth++;
    }
    return true;
}

static bool brackets_match(char opening, int closing)
{
    return (opening == '(' && closing == ')') || (opening == '[' && closing == ']') || (opening == '{' && closing == '}');
}

static bool close_bracket(struct py_tokenizer *tokenizer, int character)
{
    struct py_mode *mode = py_mode(tokenizer);
    bool inside = py_inside_fstring(tokenizer);
    if ((inside && mode->curly_depth == 0 && character == '}') || tokenizer->level == 0) {
        return false;
    }
    if (!brackets_match(tokenizer->parens[--tokenizer->level], character)) {
        return false;
    }
    if (inside) {
        mode->curly_depth--;
        if (character == '}' && mode->curly_depth == mode->expression_depth) {
            mode->expression_depth--;
            mode->regular = false;
            mode->expression_ended = false;
        }
    }
    return true;
}

static bool track_brackets(struct py_tokenizer *tokenizer, int character)
{
    if (character == '(' || character == '[' || character == '{') {
        return open_bracket(tokenizer, character);
    }
    if (character == ')' || character == ']' || character == '}') {
        return close_bracket(tokenizer, character);
    }
    return true;
}

enum py_step py_operator_token(struct py_tokenizer *tokenizer, int character)
{
    bool done = false;
    if (character == ':' || character == '}' || character == '!' || character == '{') {
        fstring_punctuation(tokenizer, character, &done);
        if (done) {
            return emit_operator(tokenizer);
        }
    }
    if (multi_character(tokenizer, character)) {
        return emit_operator(tokenizer);
    }
    if (!track_brackets(tokenizer, character) || character < 0x20 || character == 0x7F) {
        return PY_STEP_ERROR;
    }
    return emit_operator(tokenizer);
}
