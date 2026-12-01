#ifndef RIGOR_MUTATIONS_H
#define RIGOR_MUTATIONS_H

#include "generator.h"

bool mutations_apply_to(struct generator *generator, struct ast_node *node);
void mutations_of(struct generator *generator, const struct scope *scope, const struct ast_node *node);

#endif
