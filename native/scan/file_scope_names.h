#ifndef RIGOR_SCAN_FILE_SCOPE_NAMES_H
#define RIGOR_SCAN_FILE_SCOPE_NAMES_H

#include "id_map.h"
#include "tokens.h"

struct file_scope_names {
    struct names *names;
    struct id_map found;
    struct list enum_bodies;
    struct list groups;
    struct list words;
    bool saw_enum;
    bool starts_item;
    long parentheses;
    unsigned last;
};

void file_scope_names_open(struct file_scope_names *scope, struct names *names);
void file_scope_names_feed(struct file_scope_names *scope, struct token token);

#endif
