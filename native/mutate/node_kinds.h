#ifndef RIGOR_MUTATE_NODE_KINDS_H
#define RIGOR_MUTATE_NODE_KINDS_H

#include "ast.h"

bool ast_is_operator(const struct ast_node *node);
bool ast_is_inert(const struct ast_node *node);
bool ast_is_attribute(const struct ast_node *node);
bool ast_is_unmutated(const struct ast_node *node);
bool ast_is_assembler(const struct ast_node *node);
bool ast_is_constant(struct work work, struct ast_node *node);
bool ast_has_condition(const struct ast_node *node);
const struct ast_node *ast_condition(const struct ast_node *node);

#endif
