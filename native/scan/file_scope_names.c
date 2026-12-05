#include "file_scope_names.h"

#include <string.h>

struct parenthesis_group {
    bool holds_parameters;
    size_t first_word;
    long brackets;
};

void file_scope_names_open(struct file_scope_names *scope, struct names *names)
{
    memset(scope, 0, sizeof *scope);
    scope->names = names;
}

static bool inside_enum(const struct file_scope_names *scope)
{
    const bool *bodies = scope->enum_bodies.items;
    return scope->enum_bodies.count > 0 && bodies[scope->enum_bodies.count - 1];
}

static void declare(struct file_scope_names *scope, unsigned name)
{
    if (!names_is(scope->names, name, NAME_KEYWORD)) {
        id_map_add(scope->names->arena, &scope->found, name, 0);
    }
}

static void end_declaration(struct file_scope_names *scope, unsigned token)
{
    if (token == NAME_OPEN_BRACE) {
        bool *body = list_add(scope->names->arena, &scope->enum_bodies, sizeof *body);
        *body = scope->saw_enum;
    } else if (token == NAME_CLOSE_BRACE && scope->enum_bodies.count > 0) {
        scope->enum_bodies.count--;
    }
    scope->saw_enum = false;
    scope->parentheses = 0;
    scope->groups.count = 0;
    scope->words.count = 0;
    scope->last = token;
    scope->starts_item = inside_enum(scope) && token == NAME_OPEN_BRACE;
}

static struct parenthesis_group *innermost_group(const struct file_scope_names *scope)
{
    struct parenthesis_group *groups = scope->groups.items;
    return scope->groups.count == 0 ? NULL : &groups[scope->groups.count - 1];
}

static void open_group(struct file_scope_names *scope)
{
    const struct names *names = scope->names;
    bool after_name = names_is_plain_identifier(names, scope->last) && !names_is(names, scope->last, NAME_NOT_DECLARATOR);
    struct parenthesis_group *group = list_add(names->arena, &scope->groups, sizeof *group);
    group->holds_parameters = scope->last == NAME_CLOSE_PARENTHESIS || after_name;
    group->first_word = scope->words.count;
}

static void end_parameter(struct file_scope_names *scope, const struct parenthesis_group *group)
{
    const unsigned *words = scope->words.items;
    size_t count = scope->words.count - group->first_word;
    size_t kept = count > 1 ? count - 1 : count;
    for (size_t i = 0; i < kept; i++) {
        declare(scope, words[group->first_word + i]);
    }
    scope->words.count = group->first_word;
}

static void read_parameter(struct file_scope_names *scope, struct parenthesis_group *group, struct token token)
{
    if (token.name == NAME_COMMA || token.name == NAME_CLOSE_PARENTHESIS) {
        end_parameter(scope, group);
    } else if (token.name == NAME_OPEN_BRACKET || token.name == NAME_CLOSE_BRACKET) {
        group->brackets += token.name == NAME_OPEN_BRACKET ? 1 : -1;
    } else if (token.kind == TOKEN_IDENTIFIER && group->brackets == 0) {
        unsigned *word = list_add(scope->names->arena, &scope->words, sizeof *word);
        *word = token.name;
    } else if (token.kind == TOKEN_IDENTIFIER) {
        declare(scope, token.name);
    }
}

static void read_declarator(struct file_scope_names *scope, struct token token)
{
    struct parenthesis_group *group = innermost_group(scope);
    if (token.name == NAME_OPEN_PARENTHESIS) {
        open_group(scope);
    } else if (group != NULL && group->holds_parameters) {
        read_parameter(scope, group, token);
    } else if (token.kind == TOKEN_IDENTIFIER) {
        declare(scope, token.name);
    }
    if (token.name == NAME_CLOSE_PARENTHESIS && scope->groups.count > 0) {
        scope->groups.count--;
    }
}

static void read_enum_item(struct file_scope_names *scope, struct token token)
{
    if (scope->starts_item && token.kind == TOKEN_IDENTIFIER) {
        declare(scope, token.name);
    }
    scope->starts_item = false;
    if (inside_enum(scope)) {
        scope->parentheses += (token.name == NAME_OPEN_PARENTHESIS) - (token.name == NAME_CLOSE_PARENTHESIS);
        scope->starts_item = token.name == NAME_COMMA && scope->parentheses == 0;
    }
}

void file_scope_names_feed(struct file_scope_names *scope, struct token token)
{
    if (token.name == NAME_OPEN_BRACE || token.name == NAME_CLOSE_BRACE || token.name == NAME_SEMICOLON) {
        end_declaration(scope, token.name);
        return;
    }
    scope->saw_enum = scope->saw_enum || token.name == NAME_ENUM;
    if (scope->enum_bodies.count == 0) {
        read_declarator(scope, token);
    } else {
        read_enum_item(scope, token);
    }
    scope->last = token.name;
}
