#include "buffer.h"
#include "pyast.h"
#include "vectors.h"

static struct json_value *hex_string(struct arena *arena, struct text value)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    for (size_t i = 0; i < value.length; i++) {
        buffer_add_hex(&out, (unsigned char)value.bytes[i], 2);
    }
    return json_string(arena, buffer_text(&out));
}

static bool is_statement(enum py_kind kind)
{
    return kind >= PY_FUNCTION_DEF && kind <= PY_CONTINUE;
}

static bool is_expression(enum py_kind kind)
{
    return kind >= PY_BOOL_OP && kind <= PY_SLICE;
}

static bool has_name(const struct py_node *node)
{
    return node->kind == PY_NAME || node->kind == PY_ATTRIBUTE || node->kind == PY_KEYWORD;
}

static void add_constant(struct arena *arena, struct json_value *out, const struct py_node *node)
{
    json_append(arena, out, json_string(arena, text_of(py_constant_name((enum py_constant)node->detail))));
    if (node->detail == PY_CONSTANT_STR || node->detail == PY_CONSTANT_BYTES) {
        json_append(arena, out, hex_string(arena, node->text));
    }
}

static void add_details(struct arena *arena, struct json_value *out, const struct py_node *node, bool lines)
{
    if (is_statement(node->kind) || (lines && is_expression(node->kind))) {
        json_append(arena, out, json_integer(arena, (long long)node->line));
    }
    if (has_name(node)) {
        json_append(arena, out, node->has_text ? hex_string(arena, node->text) : json_new(arena, JSON_NULL));
    }
    if (node->kind == PY_CONSTANT) {
        add_constant(arena, out, node);
    }
    if (node->kind == PY_BIN_OP) {
        json_append(arena, out, json_string(arena, text_of(py_operator_name((enum py_operator)node->detail))));
    }
}

static struct json_value *dump(struct arena *arena, const struct py_node *node, bool lines)
{
    struct json_value *out = json_new(arena, JSON_ARRAY);
    json_append(arena, out, json_string(arena, text_of(py_kind_name(node->kind))));
    add_details(arena, out, node, lines);
    struct json_value *children = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < node->count; i++) {
        const struct py_node *child = node->items[i];
        if (child != NULL && !(node->kind == PY_JOINED_STR && child->kind == PY_CONSTANT)) {
            json_append(arena, children, dump(arena, child, lines && node->kind != PY_JOINED_STR));
        }
    }
    json_append(arena, out, children);
    return out;
}

static struct json_value *too_deep(struct arena *arena, size_t line)
{
    struct json_value *out = json_new(arena, JSON_ARRAY);
    json_append(arena, out, json_string(arena, text_of("too deep")));
    json_append(arena, out, json_integer(arena, (long long)line));
    return out;
}

static bool parse_vector(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    struct py_node *module = NULL;
    size_t deep_line = 0;
    enum py_parse_result parsed = py_parse(arena, input, &module, &deep_line);
    if (parsed == PY_PARSE_UNDECIDED) {
        return failure_raise(failure, "NotImplementedError", text_of("a name rigor-c cannot decide"));
    }
    if (parsed == PY_PARSE_TOO_DEEP) {
        *result = too_deep(arena, deep_line);
        return true;
    }
    *result = parsed == PY_PARSE_OK ? dump(arena, module, true) : json_string(arena, text_of("error"));
    return true;
}

int main(int argument_count, char **arguments)
{
    return vectors_check(argument_count > 1 ? arguments[1] : "tests", "pyparse_vectors.txt", parse_vector);
}
