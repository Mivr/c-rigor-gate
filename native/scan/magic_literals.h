#ifndef RIGOR_SCAN_MAGIC_LITERALS_H
#define RIGOR_SCAN_MAGIC_LITERALS_H

#include "ast_node.h"
#include "text_set.h"

struct json_value *magic_literal_facts(struct unit_files *files, const struct node *root, const struct text_set *paths);

#endif
