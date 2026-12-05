#include "header_names.h"

#include "directives.h"
#include "file_scope_names.h"
#include "lexer.h"
#include "pytext.h"

struct macro_head {
    struct text name;
    struct text parameters;
    struct text body;
};

static size_t skip_spaces(struct text value, size_t start)
{
    size_t end = start;
    while (end < value.length && (value.bytes[end] == ' ' || value.bytes[end] == '\t')) {
        end++;
    }
    return end;
}

static bool read_macro_head(struct text directive, struct macro_head *head)
{
    struct text keyword = text_of("define");
    size_t start = skip_spaces(directive, keyword.length < directive.length ? keyword.length : directive.length);
    size_t length = identifier_length(directive, start);
    if (!text_starts_with(directive, keyword) || start == keyword.length || length == 0) {
        return false;
    }
    head->name = text_slice(directive, start, start + length);
    head->body = text_from(directive, start + length);
    head->parameters = text_of("");
    size_t closing = text_find(head->body, text_of(")"), 0);
    if (head->body.length > 0 && head->body.bytes[0] == '(' && closing < head->body.length) {
        head->parameters = text_slice(head->body, 0, closing + 1);
        head->body = text_from(head->body, closing + 1);
    }
    return true;
}

static void add_name(struct names *names, struct id_map *found, unsigned name)
{
    if (!names_is(names, name, NAME_KEYWORD)) {
        id_map_add(names->arena, found, name, 0);
    }
}

static void add_identifiers(struct names *names, struct text line, const struct id_map *without, struct id_map *found)
{
    struct token_reader reader;
    struct token token;
    tokens_open(&reader, names, line);
    while (tokens_next(&reader, &token)) {
        if (token.kind == TOKEN_IDENTIFIER && !id_map_has(without, token.name)) {
            add_name(names, found, token.name);
        }
    }
}

static void add_macro_names(struct names *names, const struct macro_head *head, struct id_map *found)
{
    struct id_map nothing = {{NULL, 0, 0}, NULL, 0};
    struct id_map parameters = nothing;
    struct token_reader reader;
    struct token token;
    tokens_open(&reader, names, head->parameters);
    while (tokens_next(&reader, &token)) {
        if (token.kind == TOKEN_IDENTIFIER) {
            id_map_add(names->arena, &parameters, token.name, 0);
        }
    }
    add_name(names, found, names_add(names, head->name));
    add_identifiers(names, head->body, &parameters, found);
}

static bool is_unexpanded(struct text word)
{
    static const char *const directives[] = {"include", "include_next", "import", "error", "warning"};
    for (size_t i = 0; i < sizeof directives / sizeof directives[0]; i++) {
        if (text_is(word, directives[i])) {
            return true;
        }
    }
    return false;
}

static void add_directive_names(struct names *names, struct text directive, struct id_map *found)
{
    static const struct id_map nothing = {{NULL, 0, 0}, NULL, 0};
    size_t word = identifier_length(directive, 0);
    struct macro_head head;
    if (word == 0 || is_unexpanded(text_slice(directive, 0, word))) {
        return;
    }
    if (read_macro_head(directive, &head)) {
        add_macro_names(names, &head, found);
    } else {
        add_identifiers(names, text_from(directive, word), &nothing, found);
    }
}

void header_names_in_lines(struct names *names, const struct list *lines, struct id_map *found)
{
    static const struct id_map nothing = {{NULL, 0, 0}, NULL, 0};
    const struct logical_line *items = lines->items;
    for (size_t i = 0; i < lines->count; i++) {
        struct text directive;
        if (directive_body(items[i].text, &directive)) {
            add_directive_names(names, directive, found);
        } else {
            add_identifiers(names, items[i].text, &nothing, found);
        }
    }
}

static void feed_line(struct file_scope_names *scope, struct text line)
{
    struct token_reader reader;
    struct token token;
    tokens_open(&reader, scope->names, line);
    while (tokens_next(&reader, &token)) {
        file_scope_names_feed(scope, token);
    }
}

void header_late_names_in_lines(struct names *names, const struct list *lines, struct id_map *found)
{
    const struct logical_line *items = lines->items;
    struct file_scope_names scope;
    file_scope_names_open(&scope, names);
    for (size_t i = 0; i < lines->count; i++) {
        struct text directive;
        struct macro_head head;
        if (!directive_body(items[i].text, &directive)) {
            feed_line(&scope, items[i].text);
        } else if (read_macro_head(directive, &head)) {
            add_macro_names(names, &head, found);
        }
    }
    id_map_add_all(names->arena, found, &scope.found);
}

bool header_names_of(struct work work, struct names *names, struct text source, struct id_map *found)
{
    struct list lines = {NULL, 0, 0};
    if (!logical_lines(work, source, &lines)) {
        return false;
    }
    header_names_in_lines(names, &lines, found);
    return true;
}
