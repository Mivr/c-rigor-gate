#ifndef RIGOR_SCAN_EXTENSION_FACTS_H
#define RIGOR_SCAN_EXTENSION_FACTS_H

#include "ast_node.h"
#include "fact_rows.h"
#include "unit_files.h"

void extension_note(struct fact_rows *rows, struct unit_files *files, const struct node *node);

#endif
