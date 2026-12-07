#ifndef RIGOR_SCAN_DECLARED_TAGS_H
#define RIGOR_SCAN_DECLARED_TAGS_H

#include "linked_types.h"

struct tag_source {
    struct linked_types *types;
    struct unit_files *files;
};

bool declared_tag_defined(const struct node *tag);
const char *declared_tag_kind(const struct node *tag);
struct text declared_tag_keyword(const struct node *tag);
struct text declared_tag_text(const struct tag_source *source, const struct node *tag);

#endif
