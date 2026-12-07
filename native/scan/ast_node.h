#ifndef RIGOR_SCAN_AST_NODE_H
#define RIGOR_SCAN_AST_NODE_H

#include "ast_kinds.h"
#include "json.h"
#include "unit_files.h"

enum node_flag {
    NODE_EMPTY = 1 << 0,
    NODE_EXPRESSION = 1 << 1,
    NODE_EXPRESSION_NAME = 1 << 2,
    NODE_COMPLETE = 1 << 3,
    NODE_HAS_ELSE = 1 << 4,
    NODE_IMPLICIT = 1 << 5,
    NODE_HAS_INITIALIZER = 1 << 6,
    NODE_STATIC = 1 << 7,
    NODE_EXTERN = 1 << 8,
    NODE_STRUCT = 1 << 9,
    NODE_UNION = 1 << 10,
    NODE_HAS_ALIAS = 1 << 11,
    NODE_CALLED = 1 << 12,
    NODE_TAGGED = 1 << 13,
    NODE_TEXT_VALUE = 1 << 14
};

struct point {
    struct unit_file *file;
    long long line;
    size_t offset;
    size_t length;
};

struct spot {
    bool present;
    bool macro;
    struct point spelling;
    struct point expansion;
};

struct node {
    enum node_kind kind;
    enum cast_kind cast;
    unsigned flags;
    unsigned identity;
    unsigned previous;
    unsigned member;
    struct text name;
    struct text linked_name;
    struct text tag;
    struct text operator;
    struct text value;
    struct text type;
    struct text desugared_type;
    struct text argument_type;
    struct text argument_desugared;
    struct node *referenced;
    struct node *cleanup;
    struct node **inner;
    size_t inner_count;
    struct spot location;
    struct spot begin;
    struct spot end;
};

struct ast {
    struct unit_files *files;
    struct unit_file *current;
    struct node *root;
};

bool ast_read(struct ast *ast, const struct json_value *document);
bool node_is(const struct node *node, unsigned flag);
bool node_has_content(const struct node *node);
size_t node_child_count(const struct node *node);
struct node *node_first_child(const struct node *node);
struct node *node_only_child(const struct node *node);
struct node *node_body(const struct node *node);
struct text node_type(const struct node *node);
bool node_operator_is(const struct node *node, const char *const *operators, size_t count);

#endif
