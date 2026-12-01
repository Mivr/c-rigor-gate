#ifndef RIGOR_HIDDEN_H
#define RIGOR_HIDDEN_H

#include "generator.h"

struct sought_operator {
    const char *opcode;
    struct span left;
};

void hidden_note(struct generator *generator, struct text function, struct ast_node *node);
void hidden_note_operator(struct generator *generator, struct text function, const struct ast_node *node, struct sought_operator sought);
void hidden_finish(struct generator *generator);
struct span hidden_value_span(const struct generator *generator, const struct ast_node *node);

#endif
