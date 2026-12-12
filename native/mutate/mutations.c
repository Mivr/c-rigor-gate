#include "mutations.h"

#include "node_kinds.h"
#include "hidden.h"
#include "latin1.h"
#include "literals.h"
#include "operators.h"
#include "pytext.h"
#include "type_text.h"

static struct text joined(struct arena *arena, const struct text *parts, size_t count)
{
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < count; i++) {
        buffer_add_text(&out, parts[i]);
    }
    return buffer_text(&out);
}

static struct text written_at(const struct generator *generator, struct span span)
{
    return latin1_decode(generator->work.arena, source_slice(&generator->source, span));
}

static void negate_condition(struct generator *generator, const struct function_scope *function, const struct ast_node *node)
{
    struct span span = hidden_value_span(generator, ast_condition(node));
    if (span.known) {
        const struct text parts[] = {text_of("!("), written_at(generator, span), text_of(")")};
        generator_add(generator, function, (struct change){MUTATION_CONDITION, span, joined(generator->work.arena, parts, 3)});
    }
}

static bool is_zero_constant(const struct ast_node *node)
{
    while (ast_is(node, "ImplicitCastExpr") || ast_is(node, "CStyleCastExpr") || ast_is(node, "ParenExpr")) {
        if (node->child_count == 0) {
            return false;
        }
        node = &node->children[0];
    }
    return ast_is(node, "IntegerLiteral") && json_is_string(ast_member(node->json, "value"), "0");
}

static struct text desugared(struct work work, const struct json_value *type, struct text written)
{
    return ast_member(type, "desugaredQualType") == NULL ? written : ast_text(work, type, "desugaredQualType");
}

static void return_record(struct generator *generator, const struct function_scope *function, const struct ast_node *value)
{
    struct arena *arena = generator->work.arena;
    struct text declared = ast_text(generator->work, function->type, "qualType");
    if (ast_member(function->type, "qualType") == NULL) {
        declared = desugared(generator->work, function->type, declared);
    }
    struct span span = hidden_value_span(generator, value);
    struct text type;
    if (!span.known || !type_return(arena, declared, &type)) {
        return;
    }
    struct text original = written_at(generator, span);
    if (!type_is_empty_record(original, type)) {
        const struct text parts[] = {text_of("((void)("), original, text_of("), ("), type, text_of("){0})")};
        generator_add(generator, function, (struct change){MUTATION_RETURN_VALUE, span, joined(arena, parts, 5)});
    }
}

static bool returns_record(struct generator *generator, const struct function_scope *function)
{
    struct arena *arena = generator->work.arena;
    struct text written = ast_text(generator->work, function->type, "qualType");
    struct text declared = desugared(generator->work, function->type, written);
    written = ast_member(function->type, "qualType") == NULL ? declared : written;
    const struct json_value *typedefs = generator->declared.typedefs;
    return type_return_class(arena, written, typedefs) == RETURNS_STRUCT || type_return_class(arena, declared, typedefs) == RETURNS_STRUCT;
}

static bool is_scalar(struct text written, struct text deep)
{
    bool aggregate = type_is_aggregate(written) || type_is_aggregate(deep);
    return written.length > 0 && !type_names_complex(written) && !text_is(deep, "void") && !aggregate;
}

static void return_scalar(struct generator *generator, const struct function_scope *function, const struct ast_node *value, struct text written)
{
    const struct json_value *type = ast_object(generator->work, value->json, "type");
    struct span span = hidden_value_span(generator, value);
    if (!is_scalar(written, desugared(generator->work, type, written)) || !span.known) {
        return;
    }
    struct text original = written_at(generator, span);
    struct text replacement = text_of(text_is(original, "0") || is_zero_constant(value) ? "1" : "0");
    if (!ast_is(value, "IntegerLiteral")) {
        const struct text parts[] = {text_of("((void)("), original, text_of("), ("), written, text_of(")"), replacement, text_of(")")};
        replacement = joined(generator->work.arena, parts, 7);
    }
    generator_add(generator, function, (struct change){MUTATION_RETURN_VALUE, span, replacement});
}

static void change_return(struct generator *generator, const struct function_scope *function, const struct ast_node *node)
{
    if (node->child_count != 1) {
        return;
    }
    const struct ast_node *value = &node->children[0];
    struct text written = ast_text(generator->work, ast_object(generator->work, value->json, "type"), "qualType");
    if (returns_record(generator, function)) {
        return_record(generator, function, value);
    } else {
        return_scalar(generator, function, value, written);
    }
}

static void delete_calls(struct generator *generator, const struct function_scope *function, const struct ast_node *node)
{
    size_t count = node->child_count - (node->value_last && node->child_count > 0 ? 1 : 0);
    for (size_t i = 0; i < count; i++) {
        const struct ast_node *child = &node->children[i];
        if (!child->span.known || !ast_is(child, "CallExpr")) {
            continue;
        }
        size_t after = source_skip_blank(&generator->source, child->span.end, generator->source.data.length);
        if (source_has(&generator->source, after, text_of(";"))) {
            generator_add(generator, function, (struct change){MUTATION_STATEMENT_DELETION, child->span, text_of("(void)0")});
        }
    }
}

static enum return_class class_of_function(struct generator *generator, const struct function_scope *function, struct text written)
{
    const struct json_value *typedefs = generator->declared.typedefs;
    enum return_class returns = type_return_class(generator->work.arena, written, typedefs);
    if (returns != RETURNS_UNKNOWN) {
        return returns;
    }
    return type_return_class(generator->work.arena, desugared(generator->work, function->type, written), typedefs);
}

static void add_return(struct generator *generator, struct buffer *body, enum return_class returns, struct text written)
{
    if (returns != RETURNS_STRUCT) {
        buffer_add_string(body, returns == RETURNS_VOID ? "}" : "return 0; }");
        return;
    }
    struct text type;
    bool known = type_return(generator->work.arena, written, &type);
    buffer_add_string(body, "return (");
    buffer_add_text(body, known ? type : text_of("None"));
    buffer_add_string(body, "){0}; }");
}

static void empty_body(struct generator *generator, const struct function_scope *function)
{
    struct text written = ast_text(generator->work, function->type, "qualType");
    enum return_class returns = class_of_function(generator, function, written);
    if (returns == RETURNS_UNKNOWN || !source_has(&generator->source, function->body->span.begin, text_of("{"))) {
        return;
    }
    struct buffer body;
    buffer_start(&body, generator->work.arena);
    buffer_add_string(&body, "{ ");
    for (size_t i = 0; i < function->parameters.count; i++) {
        buffer_add_string(&body, "(void)");
        buffer_add_text(&body, list_text(&function->parameters, i));
        buffer_add_string(&body, "; ");
    }
    add_return(generator, &body, returns, written);
    generator_add(generator, function, (struct change){MUTATION_FUNCTION_BODY, function->body->span, buffer_text(&body)});
}

bool mutations_apply_to(struct generator *generator, struct ast_node *node)
{
    if (node->span.known || (ast_is_operator(node) && !ast_is_constant(generator->work, node))) {
        return true;
    }
    if (ast_has_condition(node)) {
        return hidden_value_span(generator, ast_condition(node)).known;
    }
    return ast_is(node, "ReturnStmt") && node->child_count == 1 && hidden_value_span(generator, &node->children[0]).known;
}

static void mutate_operator(struct generator *generator, const struct function_scope *function, const struct ast_node *node)
{
    if (ast_is(node, "ConditionalOperator")) {
        operators_ternary(generator, function, node);
    } else if (ast_is(node, "BinaryOperator")) {
        operators_binary(generator, function, node);
    } else {
        operators_compound(generator, function, node);
    }
}

static void mutate_expression(struct generator *generator, const struct scope *scope, const struct ast_node *node)
{
    if (ast_is(node, "UnaryOperator")) {
        operators_unary(generator, scope->function, node);
    } else if (ast_is(node, "IntegerLiteral")) {
        literals_integer(generator, scope->function, node->span);
    } else if (ast_is(node, "DeclRefExpr")) {
        literals_enumerator(generator, scope->function, node);
        literals_named_constant(generator, scope->function, node);
    } else if (ast_is(node, "StringLiteral") && scope->literals && scope->strings) {
        literals_string(generator, scope->function, node->span);
    } else if (ast_is(node, "CharacterLiteral") && scope->literals) {
        literals_character(generator, scope->function, node->span);
    }
}

void mutations_of(struct generator *generator, const struct scope *scope, const struct ast_node *node)
{
    if (ast_is_operator(node)) {
        mutate_operator(generator, scope->function, node);
    } else if (ast_has_condition(node)) {
        negate_condition(generator, scope->function, node);
    } else if (ast_is(node, "ReturnStmt")) {
        change_return(generator, scope->function, node);
    } else if (ast_is(node, "CompoundStmt")) {
        delete_calls(generator, scope->function, node);
        if (node == scope->function->body) {
            empty_body(generator, scope->function);
        }
    } else {
        mutate_expression(generator, scope, node);
    }
}
