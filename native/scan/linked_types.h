#ifndef RIGOR_SCAN_LINKED_TYPES_H
#define RIGOR_SCAN_LINKED_TYPES_H

#include "ast_node.h"
#include "id_map.h"
#include "names.h"

enum ctype_kind { CTYPE_BASE, CTYPE_POINTER, CTYPE_ARRAY, CTYPE_FUNCTION };

enum { QUALIFIER_CONST = 1, QUALIFIER_VOLATILE = 2, QUALIFIER_RESTRICT = 4, QUALIFIER_ATOMIC = 8, QUALIFIER_KINDS = 4 };

struct ctype {
    enum ctype_kind kind;
    unsigned qualifiers;
    struct text name;
    const struct ctype *inner;
    const struct ctype **parameters;
    size_t parameter_count;
    bool variadic;
    bool unprototyped;
};

struct linked_types {
    struct arena *arena;
    struct names names;
    struct id_map index;
    struct list entries;
    unsigned depth;
};

void linked_types_open(struct linked_types *types, struct arena *arena, const struct node *root);
struct text linked_type_text(struct linked_types *types, struct text type);
const struct ctype *linked_type_read(struct linked_types *types, struct text type);
const struct ctype *linked_typedef(struct linked_types *types, struct text name);
struct list linked_type_split(struct arena *arena, struct text type);

struct ctype *ctype_new(struct arena *arena, enum ctype_kind kind, const struct ctype *inner);
const struct ctype *ctype_qualified(struct arena *arena, const struct ctype *type, unsigned qualifiers);
const struct ctype *ctype_unqualified(struct arena *arena, const struct ctype *type);
const struct ctype *ctype_parameter(struct arena *arena, const struct ctype *type);
struct text ctype_base_name(struct arena *arena, const struct list *words);
struct text ctype_print(struct arena *arena, const struct ctype *type);

#endif
