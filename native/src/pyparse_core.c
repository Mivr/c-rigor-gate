#include "pyparse_state.h"

#include <string.h>

enum { PY_STACK_LIMIT = 6000, PY_MEMO_CHUNK = 256, PY_MEMO_CHUNK_SLOTS_FIRST = 16 };

const struct py_token *py_peek(const struct py_parser *parser)
{
    return &parser->tokens.chunks[parser->position / PY_TOKEN_CHUNK][parser->position % PY_TOKEN_CHUNK];
}

bool py_stopped(const struct py_parser *parser)
{
    return parser->failed;
}

bool py_check_op(const struct py_parser *parser, const char *text)
{
    const struct py_token *token = py_peek(parser);
    return !parser->failed && token->kind == PY_TOKEN_OPERATOR && text_is(token->text, text);
}

bool py_take_op(struct py_parser *parser, const char *text)
{
    if (!py_check_op(parser, text)) {
        return false;
    }
    parser->position++;
    return true;
}

bool py_check_keyword(const struct py_parser *parser, const char *text)
{
    const struct py_token *token = py_peek(parser);
    return !parser->failed && token->kind == PY_TOKEN_NAME && token->keyword && text_is(token->text, text);
}

bool py_take_keyword(struct py_parser *parser, const char *text)
{
    if (!py_check_keyword(parser, text)) {
        return false;
    }
    parser->position++;
    return true;
}

bool py_check_soft(const struct py_parser *parser, const char *text)
{
    const struct py_token *token = py_peek(parser);
    return !parser->failed && token->kind == PY_TOKEN_NAME && !token->keyword && text_is(token->text, text);
}

bool py_take_kind(struct py_parser *parser, enum py_token_kind kind)
{
    if (parser->failed || py_peek(parser)->kind != kind) {
        return false;
    }
    parser->position++;
    return true;
}

const struct py_token *py_take_name(struct py_parser *parser)
{
    const struct py_token *token = py_peek(parser);
    if (parser->failed || token->kind != PY_TOKEN_NAME || token->keyword) {
        return NULL;
    }
    parser->position++;
    return token;
}

bool py_enter(struct py_parser *parser, long weight)
{
    parser->depth += weight;
    if (parser->depth > PY_STACK_LIMIT) {
        parser->failed = true;
    }
    return !parser->failed;
}

void py_leave(struct py_parser *parser, long weight)
{
    parser->depth -= weight;
}

struct py_node *py_weighted(struct py_parser *parser, py_rule *rule, long weight)
{
    struct py_node *node = py_enter(parser, weight) ? rule(parser) : NULL;
    py_leave(parser, weight);
    return node;
}

struct py_node *py_fail(struct py_parser *parser, size_t mark)
{
    parser->position = mark;
    return NULL;
}

static void memo_add_chunk(struct py_parser *parser)
{
    size_t chunk = parser->memo_chunk_count;
    if (chunk == parser->memo_chunk_slots) {
        size_t slots = parser->memo_chunk_slots * 2 + PY_MEMO_CHUNK_SLOTS_FIRST;
        struct py_memo **grown = arena_allocate(parser->arena, slots * sizeof *grown);
        if (chunk > 0) {
            memcpy(grown, parser->memo_chunks, chunk * sizeof *grown);
        }
        parser->memo_chunks = grown;
        parser->memo_chunk_slots = slots;
    }
    size_t size = PY_MEMO_CHUNK * PY_MEMO_COUNT * sizeof **parser->memo_chunks;
    parser->memo_chunks[chunk] = arena_allocate(parser->arena, size);
    memset(parser->memo_chunks[chunk], 0, size);
    parser->memo_chunk_count = chunk + 1;
}

static struct py_memo *memo_at(struct py_parser *parser, size_t start, enum py_memo_rule rule)
{
    size_t row = start - parser->memo_base;
    while (row / PY_MEMO_CHUNK >= parser->memo_chunk_count) {
        memo_add_chunk(parser);
    }
    if (row >= parser->memo_used) {
        parser->memo_used = row + 1;
    }
    return &parser->memo_chunks[row / PY_MEMO_CHUNK][(row % PY_MEMO_CHUNK) * PY_MEMO_COUNT + rule];
}

void py_memo_restart(struct py_parser *parser)
{
    for (size_t chunk = 0; chunk * PY_MEMO_CHUNK < parser->memo_used; chunk++) {
        size_t rows = parser->memo_used - chunk * PY_MEMO_CHUNK;
        rows = rows < PY_MEMO_CHUNK ? rows : PY_MEMO_CHUNK;
        memset(parser->memo_chunks[chunk], 0, rows * PY_MEMO_COUNT * sizeof **parser->memo_chunks);
    }
    parser->memo_base = parser->position;
    parser->memo_used = 0;
}

static struct py_node *parse_from(struct py_parser *parser, size_t start, py_rule *parse)
{
    struct py_node *node = parse(parser);
    if (node == NULL) {
        parser->position = start;
    }
    return node;
}

struct py_node *py_memoized(struct py_parser *parser, enum py_memo_rule rule, py_rule *parse)
{
    size_t start = parser->position;
    if (parser->failed) {
        return NULL;
    }
    if (start < parser->memo_base) {
        return parse_from(parser, start, parse);
    }
    struct py_memo *memo = memo_at(parser, start, rule);
    if (memo->done) {
        parser->position = memo->end;
        return memo->node;
    }
    struct py_node *node = parse_from(parser, start, parse);
    memo->done = true;
    memo->end = parser->position;
    memo->node = node;
    return node;
}

struct py_node *py_new(struct py_parser *parser, enum py_kind kind, size_t line)
{
    struct py_node *node = arena_allocate(parser->arena, sizeof *node);
    memset(node, 0, sizeof *node);
    node->kind = kind;
    node->line = line;
    node->first_line = line;
    node->height = 1;
    return node;
}

struct py_node *py_add(struct py_parser *parser, struct py_node *node, struct py_node *child)
{
    if (node->count == node->capacity) {
        size_t capacity = node->capacity * 2 + 4;
        struct py_node **grown = arena_allocate(parser->arena, capacity * sizeof *grown);
        if (node->count > 0) {
            memcpy(grown, node->items, node->count * sizeof *grown);
        }
        node->items = grown;
        node->capacity = capacity;
    }
    node->items[node->count++] = child;
    if (child != NULL && child->height + 1 > node->height) {
        node->height = child->height + 1;
    }
    return node;
}

struct py_node *py_add_list(struct py_parser *parser, struct py_node *node, const struct py_list *list)
{
    for (size_t i = 0; i < list->count; i++) {
        py_add(parser, node, list->items[i]);
    }
    return node;
}

void py_list_add(struct py_parser *parser, struct py_list *list, struct py_node *node)
{
    if (list->count == list->capacity) {
        size_t capacity = list->capacity * 2 + 4;
        struct py_node **grown = arena_allocate(parser->arena, capacity * sizeof *grown);
        if (list->count > 0) {
            memcpy(grown, list->items, list->count * sizeof *grown);
        }
        list->items = grown;
        list->capacity = capacity;
    }
    list->items[list->count++] = node;
}

struct py_node *py_named(struct py_parser *parser, enum py_kind kind, const struct py_token *token)
{
    struct py_node *node = py_new(parser, kind, token->line);
    node->has_text = true;
    node->text = token->name;
    return node;
}

struct py_node *py_name_node(struct py_parser *parser, const struct py_token *token)
{
    return py_named(parser, PY_NAME, token);
}

size_t py_line(const struct py_parser *parser)
{
    return py_peek(parser)->line;
}

static void parser_start(struct py_parser *parser, struct arena *arena, const struct py_tokens *tokens)
{
    memset(parser, 0, sizeof *parser);
    parser->arena = arena;
    parser->tokens = *tokens;
}

enum py_parse_result py_parse(struct arena *arena, struct text bytes, size_t height_limit, struct py_node **module)
{
    struct text source;
    struct py_tokens tokens;
    if (!py_source_prepare(arena, bytes, &source) || !py_tokenize(arena, source, &tokens)) {
        return PY_PARSE_ERROR;
    }
    struct py_parser parser;
    parser_start(&parser, arena, &tokens);
    struct py_list body = {NULL, 0, 0};
    py_module_statements(&parser, &body);
    if (parser.failed || !py_take_kind(&parser, PY_TOKEN_END)) {
        return PY_PARSE_ERROR;
    }
    *module = py_add_list(&parser, py_new(&parser, PY_MODULE, 1), &body);
    if ((*module)->height >= height_limit) {
        return PY_PARSE_ERROR;
    }
    return parser.undecided ? PY_PARSE_UNDECIDED : PY_PARSE_OK;
}
