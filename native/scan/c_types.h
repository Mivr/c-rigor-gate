#ifndef RIGOR_SCAN_C_TYPES_H
#define RIGOR_SCAN_C_TYPES_H

#include "ast_node.h"
#include "type_tokens.h"

enum type_shape { SHAPE_UNREAD, SHAPE_UNKNOWN, SHAPE_PLAIN, SHAPE_FUNCTION, SHAPE_RECORD, SHAPE_UNNAMED_RECORD };

struct type_facts {
    struct type_tokens tokens;
    enum type_shape shape;
    unsigned shape_name;
    bool has_function;
    bool has_function_pointer;
    unsigned function;
    unsigned function_pointer;
};

struct type_set {
    bool known;
    unsigned *items;
    size_t count;
};

struct type_member {
    unsigned type;
    bool is_record;
    struct list types;
};

struct c_types {
    struct work work;
    struct names *names;
    struct type_vocabulary vocabulary;
    struct id_map typedefs;
    struct id_map record_index;
    struct id_map unnamed_index;
    struct list records;
    struct id_map variable_index;
    struct list variables;
    struct id_map fact_index;
    struct list facts;
};

void c_types_open(struct c_types *types, struct unit_files *files, struct node *root);
const struct type_facts *c_type_shape(struct c_types *types, unsigned name);
struct type_tokens c_type_tokens(struct c_types *types, struct text type);
struct json_value *c_type_function(struct c_types *types, struct text type, bool pointer);
struct type_set c_type_functions(struct c_types *types, struct text type);
struct list c_type_members(struct c_types *types, const struct node *record);
struct type_set c_type_member_functions(struct c_types *types, const struct type_member *member);
struct type_set type_set_join(struct c_types *types, const struct type_set *left, const struct type_set *right);
bool type_tokens_equal(const struct type_tokens *left, const struct type_tokens *right);
bool c_type_holds_record(struct c_types *types, struct text type, struct text record);
void c_type_note_variable(struct c_types *types, const struct node *node);
struct list c_type_typeof_types(struct c_types *types, unsigned type);
struct list c_type_typedef_types(struct c_types *types, unsigned type);
struct text c_type_unnamed_place(struct text type);

#endif
