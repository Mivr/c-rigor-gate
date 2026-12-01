#include "pyparse_state.h"

#include <string.h>

struct param_parts {
    bool lambda;
    struct py_list posonly;
    struct py_list args;
    struct py_list defaults;
    struct py_list kwonly;
    struct py_list kw_defaults;
    struct py_node *vararg;
    struct py_node *kwarg;
};

struct param {
    struct py_node *arg;
    struct py_node *value;
};

enum param_frames { LAMBDA_DEFAULT_FRAMES = 4, FUNCTION_DEFAULT_FRAMES = 11 };

enum param_default { DEFAULT_NONE, DEFAULT_REQUIRED, DEFAULT_OPTIONAL };

static bool param_end(struct py_parser *parser, const struct param_parts *parts)
{
    return py_take_op(parser, ",") || py_check_op(parser, parts->lambda ? ":" : ")");
}

static struct py_node *annotation(struct py_parser *parser, bool star)
{
    size_t mark = parser->position;
    if (!py_take_op(parser, ":")) {
        return NULL;
    }
    struct py_node *value = star ? py_star_expression(parser) : py_expression(parser);
    return value == NULL ? py_fail(parser, mark) : value;
}

static struct py_node *arg(struct py_parser *parser, const struct param_parts *parts, bool star)
{
    const struct py_token *name = py_take_name(parser);
    if (name == NULL) {
        return NULL;
    }
    struct py_node *node = py_named(parser, PY_ARG, name);
    if (parts->lambda) {
        return node;
    }
    struct py_node *value = annotation(parser, star);
    if (value == NULL && star) {
        return NULL;
    }
    return value == NULL ? node : py_add(parser, node, value);
}

static struct py_node *default_value(struct py_parser *parser, const struct param_parts *parts)
{
    long frames = parts->lambda ? LAMBDA_DEFAULT_FRAMES : FUNCTION_DEFAULT_FRAMES;
    return py_take_op(parser, "=") ? py_weighted(parser, py_expression, frames) : NULL;
}

static bool param(struct py_parser *parser, const struct param_parts *parts, enum param_default wanted, struct param *found)
{
    size_t mark = parser->position;
    found->value = NULL;
    found->arg = arg(parser, parts, false);
    if (found->arg != NULL && wanted != DEFAULT_NONE) {
        size_t before = parser->position;
        found->value = default_value(parser, parts);
        if (found->value == NULL) {
            parser->position = before;
        }
    }
    if (found->arg == NULL || (wanted == DEFAULT_REQUIRED && found->value == NULL) || !param_end(parser, parts)) {
        parser->position = mark;
        return false;
    }
    return true;
}

static size_t param_run(struct py_parser *parser, struct param_parts *parts, enum param_default wanted, struct py_list *args)
{
    size_t taken = 0;
    struct param found;
    while (param(parser, parts, wanted, &found)) {
        py_list_add(parser, args, found.arg);
        if (found.value != NULL) {
            py_list_add(parser, &parts->defaults, found.value);
        }
        taken++;
    }
    return taken;
}

static bool slash(struct py_parser *parser, const struct param_parts *parts)
{
    return py_take_op(parser, "/") && param_end(parser, parts);
}

static bool keyword_only(struct py_parser *parser, struct param_parts *parts)
{
    size_t taken = 0;
    struct param found;
    while (param(parser, parts, DEFAULT_OPTIONAL, &found)) {
        py_list_add(parser, &parts->kwonly, found.arg);
        py_list_add(parser, &parts->kw_defaults, found.value);
        taken++;
    }
    return taken > 0;
}

static void kwds(struct py_parser *parser, struct param_parts *parts)
{
    size_t mark = parser->position;
    struct param found;
    if (py_take_op(parser, "**") && param(parser, parts, DEFAULT_NONE, &found)) {
        parts->kwarg = found.arg;
        return;
    }
    parser->position = mark;
}

static bool star_annotated(struct py_parser *parser, struct param_parts *parts)
{
    size_t mark = parser->position;
    if (parts->lambda || (parts->vararg = arg(parser, parts, true)) == NULL || !param_end(parser, parts)) {
        parser->position = mark;
        return false;
    }
    return true;
}

static bool star_etc(struct py_parser *parser, struct param_parts *parts)
{
    size_t mark = parser->position;
    struct param found;
    if (py_take_op(parser, "*")) {
        bool named = param(parser, parts, DEFAULT_NONE, &found);
        parts->vararg = named ? found.arg : NULL;
        if (named || star_annotated(parser, parts) || (py_take_op(parser, ",") && keyword_only(parser, parts))) {
            if (named || parts->vararg != NULL) {
                keyword_only(parser, parts);
            }
            kwds(parser, parts);
            return true;
        }
        parser->position = mark;
        return false;
    }
    kwds(parser, parts);
    return parts->kwarg != NULL;
}

static bool slash_no_default(struct py_parser *parser, struct param_parts *parts)
{
    if (param_run(parser, parts, DEFAULT_NONE, &parts->posonly) == 0 || !slash(parser, parts)) {
        return false;
    }
    param_run(parser, parts, DEFAULT_NONE, &parts->args);
    param_run(parser, parts, DEFAULT_REQUIRED, &parts->args);
    star_etc(parser, parts);
    return true;
}

static bool slash_with_default(struct py_parser *parser, struct param_parts *parts)
{
    param_run(parser, parts, DEFAULT_NONE, &parts->posonly);
    if (param_run(parser, parts, DEFAULT_REQUIRED, &parts->posonly) == 0 || !slash(parser, parts)) {
        return false;
    }
    param_run(parser, parts, DEFAULT_REQUIRED, &parts->args);
    star_etc(parser, parts);
    return true;
}

static bool plain_parameters(struct py_parser *parser, struct param_parts *parts)
{
    if (param_run(parser, parts, DEFAULT_NONE, &parts->args) == 0) {
        return false;
    }
    param_run(parser, parts, DEFAULT_REQUIRED, &parts->args);
    star_etc(parser, parts);
    return true;
}

static bool default_parameters(struct py_parser *parser, struct param_parts *parts)
{
    if (param_run(parser, parts, DEFAULT_REQUIRED, &parts->args) == 0) {
        return false;
    }
    star_etc(parser, parts);
    return true;
}

typedef bool parameter_form(struct py_parser *parser, struct param_parts *parts);

static void reset(struct param_parts *parts, bool lambda)
{
    memset(parts, 0, sizeof *parts);
    parts->lambda = lambda;
}

static struct py_node *arguments_node(struct py_parser *parser, const struct param_parts *parts, size_t line)
{
    struct py_node *node = py_add_list(parser, py_new(parser, PY_ARGUMENTS, line), &parts->posonly);
    py_add_list(parser, node, &parts->args);
    py_add(parser, node, parts->vararg);
    py_add_list(parser, node, &parts->kwonly);
    py_add_list(parser, node, &parts->kw_defaults);
    py_add(parser, node, parts->kwarg);
    return py_add_list(parser, node, &parts->defaults);
}

struct py_node *py_parameters(struct py_parser *parser, bool lambda)
{
    static parameter_form *const forms[] = {slash_no_default, slash_with_default, plain_parameters, default_parameters, star_etc};
    struct param_parts parts;
    size_t mark = parser->position;
    size_t line = py_line(parser);
    for (size_t i = 0; i < sizeof forms / sizeof forms[0]; i++) {
        reset(&parts, lambda);
        parser->position = mark;
        if (forms[i](parser, &parts)) {
            return arguments_node(parser, &parts, line);
        }
        if (py_stopped(parser)) {
            return NULL;
        }
    }
    parser->position = mark;
    reset(&parts, lambda);
    return arguments_node(parser, &parts, line);
}

struct py_node *py_lambda(struct py_parser *parser)
{
    size_t mark = parser->position;
    size_t line = py_line(parser);
    if (!py_take_keyword(parser, "lambda") || !py_enter(parser, 1)) {
        return py_fail(parser, mark);
    }
    struct py_node *arguments = py_parameters(parser, true);
    struct py_node *body = py_take_op(parser, ":") ? py_tail_expression(parser) : NULL;
    py_leave(parser, 1);
    if (arguments == NULL || body == NULL) {
        return py_fail(parser, mark);
    }
    return py_add(parser, py_add(parser, py_new(parser, PY_LAMBDA, line), arguments), body);
}
