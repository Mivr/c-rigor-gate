#ifndef RIGOR_DECLARED_H
#define RIGOR_DECLARED_H

#include "ast.h"

struct declared {
    struct json_value *successors;
    struct json_value *typedefs;
    struct json_value *constants;
    struct json_value *header_constants;
    struct json_value *enum_words;
};

void declared_read(struct work work, const struct ast_node *root, struct declared *declared);

#endif
