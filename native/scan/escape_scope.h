#ifndef RIGOR_SCAN_ESCAPE_SCOPE_H
#define RIGOR_SCAN_ESCAPE_SCOPE_H

#include "declaration.h"
#include "fact_list.h"
#include "id_map.h"

struct placed_name {
    unsigned name;
    struct place place;
};

struct placed_span {
    const struct placed_name *items;
    struct name_span names;
};

struct escape_scope {
    struct names *names;
    struct id_map kinds;
};

void escape_scope_parameters(struct escape_scope *scope, struct name_span head);
void escape_scope_statement(struct escape_scope *scope, struct placed_span statement, struct list *found);
void escape_scope_declare(struct escape_scope *scope, struct name_span texts, bool parameter);
bool escape_scope_derives(const struct escape_scope *scope, struct name_span expression);
bool next_top_chunk(struct name_span texts, size_t *start, struct name_span *chunk);

#endif
