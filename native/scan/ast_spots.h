#ifndef RIGOR_SCAN_AST_SPOTS_H
#define RIGOR_SCAN_AST_SPOTS_H

#include "ast_node.h"

struct spot spot_read(struct ast *ast, const struct json_value *location);
const struct json_value *last_member(const struct json_value *object, const char *key);
bool fail_shape(struct work work, const char *field);

#endif
