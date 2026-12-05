#ifndef RIGOR_ACCOUNTING_H
#define RIGOR_ACCOUNTING_H

#include "json.h"
#include "work.h"

struct definitions {
    struct list outside;
    struct list inside;
};

bool roots_hold(const struct list *roots, struct text file);
bool accounting_refuse(struct work work, const struct buffer *message);
bool accounting_check(struct work work, const struct json_value *ast, const struct list *system_roots, struct definitions *claimed);

#endif
