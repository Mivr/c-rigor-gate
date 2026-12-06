#ifndef RIGOR_MUTATE_LITERALS_H
#define RIGOR_MUTATE_LITERALS_H

#include "generator.h"

void literals_integer(struct generator *generator, const struct function_scope *function, struct span span);
void literals_string(struct generator *generator, const struct function_scope *function, struct span span);
void literals_character(struct generator *generator, const struct function_scope *function, struct span span);
void literals_enumerator(struct generator *generator, const struct function_scope *function, const struct ast_node *node);
void literals_named_constant(struct generator *generator, const struct function_scope *function, const struct ast_node *node);

#endif
