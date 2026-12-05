#ifndef RIGOR_SCAN_SITES_H
#define RIGOR_SCAN_SITES_H

#include "ast_node.h"
#include "fact_rows.h"

struct site {
    struct text file;
    long long line;
};

struct site site_of(struct unit_files *files, const struct node *node);
struct site site_of_point(struct unit_files *files, const struct point *point);
struct json_value *site_json(struct arena *arena, const struct site *site);
void site_key(struct row_key *key, struct arena *arena, const struct site *site);
void add_word_fact(struct fact_rows *facts, const struct site *site, const char *field, const char *word);

#endif
