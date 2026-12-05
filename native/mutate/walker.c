#include "walker.h"

#include "node_kinds.h"
#include "code_text.h"
#include "hidden.h"
#include "mutations.h"
#include "pyrepr.h"
#include "pytext.h"
#include "sha256.h"

static void refuse_bodies(struct generator *generator, const struct ast_node *node, size_t count)
{
    struct buffer message;
    buffer_start(&message, generator->work.arena);
    buffer_add_string(&message, "function ");
    pyrepr_text(&message, ast_text(generator->work, node->json, "name"));
    buffer_add_string(&message, " has ");
    buffer_add_unsigned(&message, count);
    buffer_add_string(&message, " compound statements; the body is not unique");
    accounting_refuse(generator->work, &message);
}

static const struct ast_node *body_of(struct generator *generator, const struct ast_node *node)
{
    const struct ast_node *body = NULL;
    size_t count = 0;
    for (size_t i = 0; i < node->child_count; i++) {
        if (ast_is(&node->children[i], "CompoundStmt")) {
            body = body == NULL ? &node->children[i] : body;
            count++;
        }
    }
    if (count > 1) {
        refuse_bodies(generator, node, count);
    }
    const struct json_value *implicit = ast_member(node->json, "isImplicit");
    return implicit != NULL && json_is_truthy(implicit) ? NULL : body;
}

static void skip_function(struct generator *generator, const struct ast_node *node)
{
    struct text name = ast_text(generator->work, node->json, "name");
    struct text file = node->file == NULL ? generator->main : *node->file;
    bool in_main = text_equal(file, generator->main);
    if (!in_main && roots_hold(generator->system_roots, file)) {
        list_add_text(generator->work.arena, &generator->claimed.inside, name);
        return;
    }
    struct skipped_function *skipped = list_add(generator->work.arena, &generator->skipped, sizeof *skipped);
    *skipped = (struct skipped_function){name, file, in_main ? "macro" : "header"};
    list_add_text(generator->work.arena, &generator->claimed.outside, name);
}

static void read_parameters(struct generator *generator, const struct ast_node *node, struct function_scope *function)
{
    for (size_t i = 0; i < node->child_count; i++) {
        if (ast_is(&node->children[i], "ParmVarDecl")) {
            struct text name = ast_text(generator->work, node->children[i].json, "name");
            if (name.length > 0) {
                list_add_text(generator->work.arena, &function->parameters, name);
            }
        }
    }
}

static struct text hash_of_body(const struct generator *generator, const struct ast_node *body)
{
    struct arena *arena = generator->work.arena;
    struct buffer hash;
    buffer_start(&hash, arena);
    sha256_hex(&hash, code_normalise(arena, source_slice(&generator->source, body->span)));
    return buffer_text(&hash);
}

static void enter_function(struct generator *generator, const struct ast_node *node, struct scope *scope)
{
    struct arena *arena = generator->work.arena;
    const struct ast_node *body = body_of(generator, node);
    if (body == NULL) {
        return;
    }
    if (!body->span.known || node->name_in_macro) {
        skip_function(generator, node);
        return;
    }
    struct function_scope *function = arena_allocate(arena, sizeof *function);
    *function = (struct function_scope){.name = ast_text(generator->work, node->json, "name"), .body = body};
    function->type = ast_object(generator->work, node->json, "type");
    read_parameters(generator, node, function);
    function->body_hash = hash_of_body(generator, body);
    struct live_function *live = list_add(arena, &generator->functions, sizeof *live);
    live->name = function->name;
    live->line = source_line_at(&generator->source, node->span.known ? node->span.begin : body->span.begin);
    list_add_text(arena, &generator->claimed.outside, function->name);
    *scope = (struct scope){function, true, true, true};
}

static bool is_space(char byte)
{
    return byte == ' ' || (byte >= '\t' && byte <= '\r');
}

static bool is_unsized_array(const struct generator *generator, const struct ast_node *node)
{
    if (!node->span.known) {
        return false;
    }
    struct text declared = source_slice(&generator->source, node->span);
    declared = text_slice(declared, 0, text_find(declared, text_of("="), 0));
    for (size_t open = text_find(declared, text_of("["), 0); open < declared.length; open = text_find(declared, text_of("["), open + 1)) {
        size_t close = open + 1;
        while (close < declared.length && is_space(declared.bytes[close])) {
            close++;
        }
        if (close < declared.length && declared.bytes[close] == ']') {
            return true;
        }
    }
    return false;
}

static void mark_value(const struct ast_node *node)
{
    for (size_t i = 0; i < node->child_count; i++) {
        node->children[i].value_last = node->children[i].value_last || ast_is(&node->children[i], "CompoundStmt");
    }
}

static void enter(struct generator *generator, const struct ast_node *node, struct scope *scope)
{
    if (ast_is(node, "FunctionDecl")) {
        enter_function(generator, node, scope);
    } else if (ast_is_unmutated(node)) {
        scope->live = false;
    } else if (ast_is_attribute(node) || ast_is_assembler(node)) {
        scope->literals = false;
    } else if (ast_is(node, "VarDecl") && is_unsized_array(generator, node)) {
        scope->strings = false;
    } else if (ast_is(node, "StmtExpr")) {
        mark_value(node);
    }
}

static void visit(struct generator *generator, struct ast_node *node, const struct scope *scope)
{
    if (ast_is_empty(node)) {
        return;
    }
    struct scope inner = *scope;
    enter(generator, node, &inner);
    if (scope->function != NULL && scope->live) {
        hidden_note(generator, scope->function->name, node);
        if (mutations_apply_to(generator, node)) {
            mutations_of(generator, scope, node);
        }
    }
    for (size_t i = 0; i < node->child_count; i++) {
        visit(generator, &node->children[i], &inner);
    }
}

void walker_visit_all(struct generator *generator, struct ast_node *root)
{
    const struct scope outside = {NULL, true, true, true};
    for (size_t i = 0; i < root->child_count; i++) {
        visit(generator, &root->children[i], &outside);
    }
    hidden_finish(generator);
}
