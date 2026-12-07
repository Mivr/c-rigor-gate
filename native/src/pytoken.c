#include "pytoken_state.h"

#include "utf8.h"

#include <string.h>

int py_next_char(struct py_tokenizer *tokenizer)
{
    if (tokenizer->cursor >= tokenizer->source.length) {
        return -1;
    }
    int character = (unsigned char)tokenizer->source.bytes[tokenizer->cursor++];
    if (character == '\n') {
        tokenizer->line++;
    }
    return character;
}

void py_back(struct py_tokenizer *tokenizer, int character)
{
    if (character == -1) {
        return;
    }
    tokenizer->cursor--;
    if (tokenizer->source.bytes[tokenizer->cursor] == '\n') {
        tokenizer->line--;
    }
}

struct py_mode *py_mode(struct py_tokenizer *tokenizer)
{
    return &tokenizer->modes[tokenizer->mode_index];
}

bool py_inside_fstring(const struct py_tokenizer *tokenizer)
{
    return tokenizer->mode_index > 0;
}

static void add_chunk(struct py_tokenizer *tokenizer, size_t chunk)
{
    struct py_tokens *tokens = &tokenizer->tokens;
    if (chunk == tokenizer->chunk_slots) {
        size_t slots = tokenizer->chunk_slots * 2 + PY_TOKEN_CHUNK_SLOTS_FIRST;
        struct py_token **grown = arena_allocate(tokenizer->arena, slots * sizeof *grown);
        if (chunk > 0) {
            memcpy(grown, tokens->chunks, chunk * sizeof *grown);
        }
        tokens->chunks = grown;
        tokenizer->chunk_slots = slots;
    }
    tokens->chunks[chunk] = arena_allocate(tokenizer->arena, PY_TOKEN_CHUNK * sizeof **tokens->chunks);
}

struct py_token *py_last_token(struct py_tokenizer *tokenizer)
{
    size_t index = tokenizer->tokens.count - 1;
    return &tokenizer->tokens.chunks[index / PY_TOKEN_CHUNK][index % PY_TOKEN_CHUNK];
}

bool py_emit(struct py_tokenizer *tokenizer, enum py_token_kind kind, size_t start, size_t end)
{
    if (tokenizer->tokens.count % PY_TOKEN_CHUNK == 0) {
        add_chunk(tokenizer, tokenizer->tokens.count / PY_TOKEN_CHUNK);
    }
    tokenizer->tokens.count++;
    struct py_token *token = py_last_token(tokenizer);
    memset(token, 0, sizeof *token);
    token->kind = kind;
    token->start = start;
    token->end = end;
    token->line = tokenizer->start_line;
    token->text.bytes = tokenizer->source.bytes + start;
    token->text.length = end - start;
    return true;
}

static void mark_start(struct py_tokenizer *tokenizer)
{
    tokenizer->start = tokenizer->cursor;
    tokenizer->start_line = tokenizer->line;
}

static int continuation_line(struct py_tokenizer *tokenizer)
{
    int character = py_next_char(tokenizer);
    if (character != '\n') {
        return -1;
    }
    character = py_next_char(tokenizer);
    if (character == -1) {
        return -1;
    }
    py_back(tokenizer, character);
    return character;
}

struct indentation {
    int column;
    int alt_column;
    int continued_column;
};

static int measure_indentation(struct py_tokenizer *tokenizer, struct indentation *found)
{
    for (;;) {
        int character = py_next_char(tokenizer);
        if (character == ' ') {
            found->column++;
            found->alt_column++;
        } else if (character == '\t') {
            found->column = (found->column / PY_TAB_SIZE + 1) * PY_TAB_SIZE;
            found->alt_column++;
        } else if (character == '\f') {
            found->column = 0;
            found->alt_column = 0;
        } else if (character == '\\') {
            found->continued_column = found->continued_column != 0 ? found->continued_column : found->column;
            if (continuation_line(tokenizer) == -1) {
                return -2;
            }
        } else {
            return character;
        }
    }
}

static enum py_step indent_more(struct py_tokenizer *tokenizer, struct indentation found)
{
    if (tokenizer->indent + 1 >= PY_MAX_INDENT || found.alt_column <= tokenizer->alt_columns[tokenizer->indent]) {
        return PY_STEP_ERROR;
    }
    tokenizer->pending++;
    tokenizer->indent++;
    tokenizer->columns[tokenizer->indent] = found.column;
    tokenizer->alt_columns[tokenizer->indent] = found.alt_column;
    return PY_STEP_TOKEN;
}

static enum py_step indent_change(struct py_tokenizer *tokenizer, struct indentation found)
{
    if (found.column > tokenizer->columns[tokenizer->indent]) {
        return indent_more(tokenizer, found);
    }
    while (tokenizer->indent > 0 && found.column < tokenizer->columns[tokenizer->indent]) {
        tokenizer->pending--;
        tokenizer->indent--;
    }
    if (found.column != tokenizer->columns[tokenizer->indent] || found.alt_column != tokenizer->alt_columns[tokenizer->indent]) {
        return PY_STEP_ERROR;
    }
    return PY_STEP_TOKEN;
}

static enum py_step line_start(struct py_tokenizer *tokenizer)
{
    struct indentation found = {0, 0, 0};
    tokenizer->at_line_start = false;
    int character = measure_indentation(tokenizer, &found);
    if (character == -2) {
        return PY_STEP_ERROR;
    }
    py_back(tokenizer, character);
    tokenizer->blank_line = character == '#' || character == '\n' || character == '\r';
    if (tokenizer->blank_line || tokenizer->level != 0) {
        return PY_STEP_TOKEN;
    }
    if (found.continued_column != 0) {
        found.column = found.continued_column;
        found.alt_column = found.continued_column;
    }
    return indent_change(tokenizer, found);
}

static enum py_step pending_token(struct py_tokenizer *tokenizer)
{
    mark_start(tokenizer);
    if (tokenizer->pending < 0) {
        tokenizer->pending++;
        return py_emit(tokenizer, PY_TOKEN_DEDENT, tokenizer->cursor, tokenizer->cursor) ? PY_STEP_TOKEN : PY_STEP_ERROR;
    }
    tokenizer->pending--;
    return py_emit(tokenizer, PY_TOKEN_INDENT, tokenizer->cursor, tokenizer->cursor) ? PY_STEP_TOKEN : PY_STEP_ERROR;
}

static int skip_spaces(struct py_tokenizer *tokenizer)
{
    int character = py_next_char(tokenizer);
    while (character == ' ' || character == '\t' || character == '\f') {
        character = py_next_char(tokenizer);
    }
    py_back(tokenizer, character);
    mark_start(tokenizer);
    return py_next_char(tokenizer);
}

static int skip_comment(struct py_tokenizer *tokenizer, int character)
{
    while (character != -1 && character != '\n' && character != '\r') {
        character = py_next_char(tokenizer);
    }
    return character;
}

static enum py_step newline_token(struct py_tokenizer *tokenizer)
{
    tokenizer->at_line_start = true;
    if (tokenizer->blank_line || tokenizer->level > 0) {
        return PY_STEP_AGAIN;
    }
    py_emit(tokenizer, PY_TOKEN_NEWLINE, tokenizer->start, tokenizer->cursor - 1);
    return PY_STEP_TOKEN;
}

static enum py_step dot_token(struct py_tokenizer *tokenizer)
{
    int character = py_next_char(tokenizer);
    if (character >= '0' && character <= '9') {
        return py_fraction_token(tokenizer, character);
    }
    if (character == '.') {
        int third = py_next_char(tokenizer);
        if (third == '.') {
            py_emit(tokenizer, PY_TOKEN_OPERATOR, tokenizer->start, tokenizer->cursor);
            return PY_STEP_TOKEN;
        }
        py_back(tokenizer, third);
    }
    py_back(tokenizer, character);
    py_emit(tokenizer, PY_TOKEN_OPERATOR, tokenizer->start, tokenizer->cursor);
    return PY_STEP_TOKEN;
}

static enum py_step continuation_token(struct py_tokenizer *tokenizer)
{
    if (py_next_char(tokenizer) != '\n') {
        return PY_STEP_ERROR;
    }
    int character = py_next_char(tokenizer);
    if (character == -1) {
        return PY_STEP_ERROR;
    }
    py_back(tokenizer, character);
    tokenizer->continued = true;
    return PY_STEP_AGAIN;
}

static enum py_step end_token(struct py_tokenizer *tokenizer)
{
    if (tokenizer->level != 0) {
        return PY_STEP_ERROR;
    }
    py_emit(tokenizer, PY_TOKEN_END, tokenizer->cursor, tokenizer->cursor);
    return PY_STEP_TOKEN;
}

static enum py_step symbol_token(struct py_tokenizer *tokenizer, int character)
{
    if (character == '.') {
        return dot_token(tokenizer);
    }
    if (character >= '0' && character <= '9') {
        return py_number_token(tokenizer, character);
    }
    if (character == '"' || character == '\'') {
        return py_string_token(tokenizer, character);
    }
    return character == '\\' ? continuation_token(tokenizer) : py_operator_token(tokenizer, character);
}

static enum py_step token_body(struct py_tokenizer *tokenizer)
{
    int character = skip_spaces(tokenizer);
    if (character == '#') {
        character = skip_comment(tokenizer, character);
    }
    if (character == -1) {
        return end_token(tokenizer);
    }
    if (py_is_identifier_start(character)) {
        return py_word_token(tokenizer, character);
    }
    return character == '\n' ? newline_token(tokenizer) : symbol_token(tokenizer, character);
}

static enum py_step normal_token(struct py_tokenizer *tokenizer)
{
    tokenizer->blank_line = false;
    if (tokenizer->at_line_start && line_start(tokenizer) == PY_STEP_ERROR) {
        return PY_STEP_ERROR;
    }
    if (tokenizer->pending != 0) {
        return pending_token(tokenizer);
    }
    return token_body(tokenizer);
}

static enum py_step next_token(struct py_tokenizer *tokenizer)
{
    struct py_mode *mode = py_mode(tokenizer);
    if (mode->fstring && !mode->regular) {
        return py_fstring_token(tokenizer);
    }
    return normal_token(tokenizer);
}

bool py_tokenize(struct arena *arena, struct text source, struct py_tokens *tokens)
{
    struct py_tokenizer *tokenizer = arena_allocate(arena, sizeof *tokenizer);
    memset(tokenizer, 0, sizeof *tokenizer);
    tokenizer->arena = arena;
    tokenizer->source = source;
    tokenizer->line = 1;
    tokenizer->at_line_start = true;
    while (tokenizer->tokens.count == 0 || py_last_token(tokenizer)->kind != PY_TOKEN_END) {
        if (next_token(tokenizer) == PY_STEP_ERROR) {
            return false;
        }
    }
    *tokens = tokenizer->tokens;
    return true;
}

static struct text translate_newlines(struct arena *arena, struct text bytes)
{
    char *out = arena_allocate(arena, bytes.length + 2);
    size_t length = 0;
    for (size_t i = 0; i < bytes.length; i++) {
        char byte = bytes.bytes[i];
        if (byte == '\r' && i + 1 < bytes.length && bytes.bytes[i + 1] == '\n') {
            i++;
        }
        out[length++] = byte == '\r' ? '\n' : byte;
    }
    if (length > 0 && out[length - 1] != '\n') {
        out[length++] = '\n';
    }
    struct text translated = {out, length};
    return translated;
}

bool py_source_prepare(struct arena *arena, struct text bytes, struct text *source)
{
    struct utf8_problem problem;
    if (utf8_find_problem(bytes, &problem) || (bytes.length > 0 && memchr(bytes.bytes, 0, bytes.length) != NULL)) {
        return false;
    }
    *source = translate_newlines(arena, bytes);
    return true;
}
