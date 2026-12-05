#ifndef RIGOR_MUTATE_OPERATORS_H
#define RIGOR_MUTATE_OPERATORS_H

#include "generator.h"

void operators_binary(struct generator *generator, const struct function_scope *function, const struct ast_node *node);
void operators_compound(struct generator *generator, const struct function_scope *function, const struct ast_node *node);
void operators_ternary(struct generator *generator, const struct function_scope *function, const struct ast_node *node);
void operators_unary(struct generator *generator, const struct function_scope *function, const struct ast_node *node);

#endif
