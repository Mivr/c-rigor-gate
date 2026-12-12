#ifndef RIGOR_GENERATOR_H
#define RIGOR_GENERATOR_H

#include "accounting.h"
#include "ast.h"
#include "declared.h"

enum mutation {
    MUTATION_RELATIONAL,
    MUTATION_ARITHMETIC,
    MUTATION_LOGICAL,
    MUTATION_NOT_REMOVAL,
    MUTATION_COMPOUND_ASSIGNMENT,
    MUTATION_INCREMENT,
    MUTATION_INTEGER_LITERAL,
    MUTATION_CONDITION,
    MUTATION_RETURN_VALUE,
    MUTATION_STATEMENT_DELETION,
    MUTATION_FUNCTION_BODY,
    MUTATION_ENUM_CONSTANT,
    MUTATION_STRING_LITERAL,
    MUTATION_CHAR_LITERAL,
    MUTATION_NAMED_CONSTANT
};

struct change {
    enum mutation mutation;
    struct span span;
    struct text replacement;
};

struct mutant {
    struct span span;
    struct text original;
    struct text replacement;
    enum mutation mutation;
    struct text function;
    struct text body_hash;
    size_t line;
    size_t order;
};

struct live_function {
    struct text name;
    size_t line;
};

struct skipped_function {
    struct text name;
    struct text file;
    const char *reason;
};

struct hidden_code {
    struct text function;
    struct text macro;
    size_t line;
    struct text defined_in;
};

struct header_read {
    struct text file;
    size_t begin;
    size_t end;
    struct text name;
    struct text function;
    struct json_value *uses;
};

struct pasted_token {
    struct text function;
    struct text macro;
    struct span use;
};

struct function_scope {
    struct text name;
    struct list parameters;
    const struct json_value *type;
    const struct ast_node *body;
    struct text body_hash;
};

struct scope {
    const struct function_scope *function;
    bool live;
    bool literals;
    bool strings;
};

struct generator {
    struct work work;
    struct source source;
    struct text main;
    const struct list *system_roots;
    struct declared declared;
    struct list mutants;
    struct list functions;
    struct list skipped;
    struct list hidden;
    struct list pasted;
    struct list header_reads;
    struct json_value *header_seen;
    struct json_value *hidden_seen;
    struct json_value *known_system;
    struct definitions claimed;
};

void generator_add(struct generator *generator, const struct function_scope *function, struct change change);

#endif
