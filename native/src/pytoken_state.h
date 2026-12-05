#ifndef RIGOR_PYTOKEN_STATE_H
#define RIGOR_PYTOKEN_STATE_H

#include "pyast.h"
#include "pytoken.h"

enum { PY_MAX_FSTRING_LEVEL = 150, PY_MAX_EXPR_NESTING = 3, PY_TAB_SIZE = 8 };

enum py_step { PY_STEP_TOKEN, PY_STEP_AGAIN, PY_STEP_ERROR };

struct py_mode {
    bool fstring;
    bool regular;
    bool raw;
    bool expression_ended;
    int quote;
    int quote_size;
    int curly_depth;
    int expression_depth;
};

struct py_tokenizer {
    struct arena *arena;
    struct text source;
    size_t cursor;
    size_t line;
    size_t start;
    size_t start_line;
    int level;
    char parens[PY_NESTING_LIMIT];
    int indent;
    int columns[PY_NESTING_LIMIT + 1];
    int alt_columns[PY_NESTING_LIMIT + 1];
    int pending;
    bool at_line_start;
    bool blank_line;
    bool continued;
    int mode_index;
    struct py_mode modes[PY_MAX_FSTRING_LEVEL + 1];
    struct py_token *tokens;
    size_t count;
    size_t capacity;
    size_t deep_line;
};

int py_next_char(struct py_tokenizer *tokenizer);
void py_back(struct py_tokenizer *tokenizer, int character);
struct py_mode *py_mode(struct py_tokenizer *tokenizer);
bool py_inside_fstring(const struct py_tokenizer *tokenizer);
bool py_emit(struct py_tokenizer *tokenizer, enum py_token_kind kind, size_t start, size_t end);
bool py_is_identifier_start(int character);
bool py_is_identifier_char(int character);

enum py_step py_number_token(struct py_tokenizer *tokenizer, int character);
enum py_step py_fraction_token(struct py_tokenizer *tokenizer, int character);
enum py_step py_word_token(struct py_tokenizer *tokenizer, int character);
enum py_step py_string_token(struct py_tokenizer *tokenizer, int quote);
enum py_step py_fstring_start(struct py_tokenizer *tokenizer, int quote);
enum py_step py_fstring_token(struct py_tokenizer *tokenizer);
enum py_step py_operator_token(struct py_tokenizer *tokenizer, int character);
bool py_identifier_name(struct py_tokenizer *tokenizer, struct py_token *token);

#endif
