#ifndef RIGOR_SCAN_MACRO_NUMBERS_H
#define RIGOR_SCAN_MACRO_NUMBERS_H

#include "ast_node.h"
#include "id_map.h"
#include "text_set.h"

struct macro_table {
    bool built;
    struct id_map by_name;
    struct list bodies;
};

bool point_in_product(const struct point *point);
void macro_table_build(struct unit_files *files, const struct text_set *paths, struct macro_table *table);
bool macro_makes_number(struct unit_files *files, const struct macro_table *table, const struct point *expansion);

#endif
