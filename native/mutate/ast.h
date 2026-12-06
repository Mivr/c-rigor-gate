#ifndef RIGOR_MUTATE_AST_H
#define RIGOR_MUTATE_AST_H

#include "json.h"
#include "source.h"

enum origin_part { ORIGIN_LOCATION, ORIGIN_BEGIN, ORIGIN_END, ORIGIN_PARTS };

struct ast_place {
    struct text file;
    bool has_offset;
    size_t offset;
    size_t length;
};

struct ast_origin {
    enum origin_part part;
    struct ast_place spelled;
    struct ast_place expanded;
};

enum ast_constant { CONSTANT_UNKNOWN, CONSTANT_NO, CONSTANT_YES };

struct ast_node {
    const struct json_value *json;
    struct text kind;
    struct ast_node *children;
    size_t child_count;
    struct span span;
    struct span shown;
    const struct text *file;
    const struct ast_place *outside;
    bool name_in_macro;
    bool value_last;
    enum ast_constant constant;
    struct ast_origin *origins;
    size_t origin_count;
};

struct ast_reader {
    struct work work;
    struct text main;
    struct text data;
    struct text file;
    bool main_seen;
};

bool ast_malformed(struct work work);
const struct json_value *ast_member(const struct json_value *object, const char *key);
struct text ast_text(struct work work, const struct json_value *object, const char *key);
const struct json_value *ast_object(struct work work, const struct json_value *object, const char *key);
bool ast_is(const struct ast_node *node, const char *kind);
bool ast_is_empty(const struct ast_node *node);
void ast_node_read(struct ast_reader *reader, const struct json_value *json, struct ast_node *node);

#endif
