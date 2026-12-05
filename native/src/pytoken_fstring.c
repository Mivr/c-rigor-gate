#include "pytoken_state.h"

struct middle_scan {
    struct py_mode *mode;
    int end_size;
    bool unicode_escape;
};

static enum py_step emit_middle(struct py_tokenizer *tokenizer, size_t end)
{
    py_emit(tokenizer, PY_TOKEN_FSTRING_MIDDLE, tokenizer->start, end);
    return PY_STEP_TOKEN;
}

static bool in_format_spec(const struct py_mode *mode)
{
    return mode->expression_ended;
}

static enum py_step enter_expression(struct py_mode *mode)
{
    mode->expression_depth++;
    mode->expression_ended = false;
    if (mode->expression_depth >= PY_MAX_EXPR_NESTING) {
        return PY_STEP_ERROR;
    }
    mode->regular = true;
    return PY_STEP_TOKEN;
}

static enum py_step open_brace(struct py_tokenizer *tokenizer, struct py_mode *mode, int character)
{
    int peek = py_next_char(tokenizer);
    if (peek != '{' || in_format_spec(mode)) {
        py_back(tokenizer, peek);
        py_back(tokenizer, character);
        if (enter_expression(mode) == PY_STEP_ERROR) {
            return PY_STEP_ERROR;
        }
        return emit_middle(tokenizer, tokenizer->cursor);
    }
    return emit_middle(tokenizer, tokenizer->cursor - 1);
}

static enum py_step close_brace(struct py_tokenizer *tokenizer, struct middle_scan *scan, int character)
{
    if (scan->unicode_escape) {
        return emit_middle(tokenizer, tokenizer->cursor);
    }
    int peek = py_next_char(tokenizer);
    if (peek == '}' && !in_format_spec(scan->mode) && scan->mode->curly_depth == 0) {
        return emit_middle(tokenizer, tokenizer->cursor - 1);
    }
    py_back(tokenizer, peek);
    py_back(tokenizer, character);
    scan->mode->regular = true;
    scan->mode->expression_ended = false;
    return emit_middle(tokenizer, tokenizer->cursor);
}

static bool backslash(struct py_tokenizer *tokenizer, struct middle_scan *scan)
{
    int peek = py_next_char(tokenizer);
    if (peek == '{' || peek == '}') {
        py_back(tokenizer, peek);
        return true;
    }
    if (!scan->mode->raw && peek == 'N') {
        peek = py_next_char(tokenizer);
        if (peek == '{') {
            scan->unicode_escape = true;
        } else {
            py_back(tokenizer, peek);
        }
    }
    return true;
}

static enum py_step line_end(struct py_tokenizer *tokenizer, struct py_mode *mode, int character)
{
    if (in_format_spec(mode) && character == '\n') {
        py_back(tokenizer, character);
        mode->regular = true;
        mode->expression_ended = false;
        return emit_middle(tokenizer, tokenizer->cursor);
    }
    return PY_STEP_ERROR;
}

static bool middle_character(struct py_tokenizer *tokenizer, struct middle_scan *scan, int character, enum py_step *step)
{
    if (character == scan->mode->quote) {
        scan->end_size++;
        return false;
    }
    scan->end_size = 0;
    if (character == '{') {
        *step = open_brace(tokenizer, scan->mode, character);
        return true;
    }
    if (character == '}') {
        *step = close_brace(tokenizer, scan, character);
        return true;
    }
    if (character == '\\') {
        backslash(tokenizer, scan);
    }
    return false;
}

static enum py_step scan_middle(struct py_tokenizer *tokenizer, struct middle_scan *scan)
{
    enum py_step step = PY_STEP_TOKEN;
    while (scan->end_size != scan->mode->quote_size) {
        int character = py_next_char(tokenizer);
        if (character == -1 || (scan->mode->quote_size == 1 && character == '\n')) {
            return line_end(tokenizer, scan->mode, character);
        }
        if (middle_character(tokenizer, scan, character, &step)) {
            return step;
        }
    }
    for (int i = 0; i < scan->mode->quote_size; i++) {
        py_back(tokenizer, scan->mode->quote);
    }
    return emit_middle(tokenizer, tokenizer->cursor);
}

static bool at_end_quote(struct py_tokenizer *tokenizer, const struct py_mode *mode)
{
    for (int i = 0; i < mode->quote_size; i++) {
        int quote = py_next_char(tokenizer);
        if (quote != mode->quote) {
            py_back(tokenizer, quote);
            return false;
        }
    }
    return true;
}

static bool expression_starts(struct py_tokenizer *tokenizer)
{
    int character = py_next_char(tokenizer);
    if (character != '{') {
        py_back(tokenizer, character);
        return false;
    }
    int peek = py_next_char(tokenizer);
    py_back(tokenizer, peek);
    py_back(tokenizer, character);
    return peek != '{';
}

enum py_step py_fstring_token(struct py_tokenizer *tokenizer)
{
    struct py_mode *mode = py_mode(tokenizer);
    tokenizer->start = tokenizer->cursor;
    tokenizer->start_line = tokenizer->line;
    if (expression_starts(tokenizer)) {
        return enter_expression(mode) == PY_STEP_ERROR ? PY_STEP_ERROR : PY_STEP_AGAIN;
    }
    if (at_end_quote(tokenizer, mode)) {
        py_emit(tokenizer, PY_TOKEN_FSTRING_END, tokenizer->start, tokenizer->cursor);
        tokenizer->mode_index--;
        return PY_STEP_TOKEN;
    }
    struct middle_scan scan = {mode, 0, false};
    return scan_middle(tokenizer, &scan);
}
