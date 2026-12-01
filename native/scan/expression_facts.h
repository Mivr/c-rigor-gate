#ifndef RIGOR_SCAN_EXPRESSION_FACTS_H
#define RIGOR_SCAN_EXPRESSION_FACTS_H

#include "ast_node.h"

struct json_value *side_effect_facts(struct unit_files *files, struct node *body);
struct json_value *plain_char_facts(struct unit_files *files, struct node *body);

#endif
