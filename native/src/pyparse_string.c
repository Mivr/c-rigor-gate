#include "pyparse_state.h"

#include "buffer.h"
#include "pystring.h"

struct string_parts {
    bool bytes;
    bool text;
    bool formatted;
    bool undecided;
    struct buffer value;
    struct py_node *joined;
};

static void decoded(struct py_parser *parser, enum py_decode result)
{
    if (result == PY_DECODE_SYNTAX) {
        parser->failed = true;
    } else if (result == PY_DECODE_UNDECIDED) {
        parser->undecided = true;
    }
}

static struct py_node *string_constant(struct py_parser *parser, size_t line)
{
    struct py_node *node = py_new(parser, PY_CONSTANT, line);
    node->detail = PY_CONSTANT_STR;
    return node;
}

static void fstring_text(struct py_parser *parser, struct py_node *joined, const struct py_token *token, bool raw)
{
    struct text value = {"", 0};
    decoded(parser, py_fstring_text(parser->arena, token->text, raw, &value));
    if (value.length > 0) {
        struct py_node *constant = string_constant(parser, token->line);
        constant->has_text = true;
        constant->text = value;
        py_add(parser, joined, constant);
    }
}

static struct py_node *replacement_field(struct py_parser *parser);

static struct py_node *spec_result(struct py_parser *parser, struct py_node *spec, size_t parts, bool single_text)
{
    bool fields = false;
    for (size_t i = 0; i < spec->count; i++) {
        fields = fields || spec->items[i]->kind != PY_CONSTANT;
    }
    if (parts == 0 || (parts == 1 && single_text) || fields) {
        return spec;
    }
    struct buffer value;
    buffer_start(&value, parser->arena);
    buffer_add(&value, "", 0);
    for (size_t i = 0; i < spec->count; i++) {
        buffer_add_text(&value, spec->items[i]->text);
    }
    struct py_node *constant = string_constant(parser, spec->line);
    constant->has_text = true;
    constant->text = buffer_text(&value);
    return constant;
}

static struct py_node *format_spec(struct py_parser *parser, size_t line)
{
    struct py_node *spec = py_new(parser, PY_JOINED_STR, line);
    size_t parts = 0;
    bool single_text = false;
    for (;; parts++) {
        const struct py_token *token = py_peek(parser);
        if (py_take_kind(parser, PY_TOKEN_FSTRING_MIDDLE)) {
            fstring_text(parser, spec, token, false);
            single_text = parts == 0;
            continue;
        }
        struct py_node *field = replacement_field(parser);
        if (field == NULL) {
            return spec_result(parser, spec, parts, single_text);
        }
        py_add(parser, spec, field);
    }
}

static void conversion(struct py_parser *parser)
{
    size_t mark = parser->position;
    const struct py_token *bang = py_peek(parser);
    const struct py_token *name = NULL;
    if (!py_take_op(parser, "!") || (name = py_take_name(parser)) == NULL) {
        parser->position = mark;
        return;
    }
    bool single = name->name.length == 1 && (name->name.bytes[0] == 's' || name->name.bytes[0] == 'r' || name->name.bytes[0] == 'a');
    if (name->start != bang->end || !single) {
        parser->failed = true;
    }
}

static struct py_node *replacement_field(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    struct py_node *value = NULL;
    if (!py_take_op(parser, "{") || (value = py_weighted(parser, py_annotated_rhs, 10)) == NULL) {
        return py_fail(parser, mark);
    }
    struct py_node *node = py_add(parser, py_new(parser, PY_FORMATTED_VALUE, line), value);
    py_take_op(parser, "=");
    conversion(parser);
    size_t colon_line = py_line(parser);
    if (py_take_op(parser, ":")) {
        py_add(parser, node, format_spec(parser, colon_line));
    }
    return py_take_op(parser, "}") ? node : py_fail(parser, mark);
}

static struct py_node *fstring(struct py_parser *parser)
{
    const struct py_token *start = py_peek(parser);
    size_t mark = parser->position;
    if (!py_take_kind(parser, PY_TOKEN_FSTRING_START)) {
        return NULL;
    }
    struct py_node *joined = py_new(parser, PY_JOINED_STR, start->line);
    for (;;) {
        const struct py_token *token = py_peek(parser);
        if (py_take_kind(parser, PY_TOKEN_FSTRING_MIDDLE)) {
            fstring_text(parser, joined, token, start->raw_fstring);
            continue;
        }
        struct py_node *field = replacement_field(parser);
        if (field == NULL) {
            break;
        }
        py_add(parser, joined, field);
    }
    return py_take_kind(parser, PY_TOKEN_FSTRING_END) ? joined : py_fail(parser, mark);
}

static bool fstring_part(struct py_parser *parser, struct string_parts *parts)
{
    struct py_node *joined = fstring(parser);
    if (joined == NULL) {
        return false;
    }
    parts->formatted = true;
    py_add_list(parser, parts->joined, &(struct py_list){joined->items, joined->count, joined->count});
    return true;
}

static bool string_part(struct py_parser *parser, struct string_parts *parts)
{
    const struct py_token *token = py_peek(parser);
    if (token->kind == PY_TOKEN_FSTRING_START) {
        return fstring_part(parser, parts);
    }
    if (!py_take_kind(parser, PY_TOKEN_STRING)) {
        return false;
    }
    struct py_literal literal;
    decoded(parser, py_string_literal(parser->arena, token->text, &literal));
    parts->bytes = parts->bytes || literal.bytes;
    parts->text = parts->text || !literal.bytes;
    buffer_add_text(&parts->value, literal.value);
    if (!literal.bytes && literal.value.length > 0) {
        py_add(parser, parts->joined, string_constant(parser, token->line));
    }
    return true;
}

static struct py_node *strings_result(struct py_parser *parser, struct string_parts *parts)
{
    if (parts->bytes && (parts->text || parts->formatted)) {
        parser->failed = true;
        return NULL;
    }
    if (parts->formatted) {
        return parts->joined;
    }
    struct py_node *node = py_new(parser, PY_CONSTANT, parts->joined->line);
    node->detail = parts->bytes ? PY_CONSTANT_BYTES : PY_CONSTANT_STR;
    node->has_text = true;
    node->text = buffer_text(&parts->value);
    return node;
}

static struct py_node *strings_body(struct py_parser *parser)
{
    struct string_parts parts = {false, false, false, false, {0}, py_new(parser, PY_JOINED_STR, py_line(parser))};
    buffer_start(&parts.value, parser->arena);
    buffer_add(&parts.value, "", 0);
    size_t count = 0;
    while (!py_stopped(parser) && string_part(parser, &parts)) {
        count++;
    }
    if (count == 0 || py_stopped(parser)) {
        return NULL;
    }
    return strings_result(parser, &parts);
}

struct py_node *py_strings(struct py_parser *parser)
{
    return py_memoized(parser, PY_MEMO_STRINGS, strings_body);
}
