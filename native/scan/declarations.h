#ifndef RIGOR_SCAN_DECLARATIONS_H
#define RIGOR_SCAN_DECLARATIONS_H

#include "ast_node.h"

enum name_scope { SCOPE_FILE, SCOPE_BLOCK, SCOPE_MEMBER };

struct declared_child {
    const struct node *node;
    enum name_scope scope;
};

enum name_scope declared_scope(const struct node *parent, const struct node *child, enum name_scope scope);
const char *declared_linkage(const struct declared_child *child);
bool declared_definition(const struct node *node);
struct json_value *declared_names(struct unit_files *files, const struct node *root);
struct json_value *declared_types(struct unit_files *files, const struct node *root);

#endif
