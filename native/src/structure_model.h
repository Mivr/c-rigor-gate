#ifndef RIGOR_STRUCTURE_MODEL_H
#define RIGOR_STRUCTURE_MODEL_H

#include "judge.h"
#include "structure_data.h"

struct structure_ident {
    struct text file;
    struct json_value *line;
};

struct structure_unit_ref {
    size_t module;
    const struct structure_unit *unit;
};

struct structure_function_ref {
    size_t module;
    const struct structure_function *func;
};

struct structure_node {
    struct text handle;
    struct json_value *name;
    const struct structure_function *func;
    size_t *modules;
    size_t module_count;
    struct structure_ident *idents;
    const struct structure_function **defined;
    size_t *defined_modules;
    size_t ident_count;
};

struct structure_file_entry {
    const struct structure_file *fact;
    size_t first_module;
};

struct structure_key {
    struct text key;
    size_t node;
};

struct structure_graph {
    size_t *starts;
    size_t *edges;
};

struct structure_site_entry {
    struct text file;
    struct json_value *line;
    struct text kind;
    const struct text *type;
    bool pointer;
    const struct text *reason;
};

struct structure_site_list {
    struct structure_site_entry *items;
    size_t count;
};

struct structure_taken {
    size_t module;
    size_t node;
    const struct text **types;
    size_t type_count;
};

struct structure_involved {
    struct text type;
    struct text where;
};

struct structure_typing {
    bool enabled;
    bool has_reason;
    struct text reason;
    struct structure_involved *involved;
    size_t involved_count;
};

struct structure_model {
    struct judge_context *context;
    struct arena *arena;
    const struct structure **graded;
    size_t graded_count;
    const struct structure **loaded;
    struct structure_unit_ref *units;
    size_t unit_count;
    struct structure_unit_ref *loaded_units;
    struct structure_function_ref *functions;
    size_t function_count;
    struct structure_node *nodes;
    size_t node_count;
    struct structure_file_entry *files;
    size_t file_count;
    struct structure_key *keys;
    size_t key_count;
    struct structure_graph graph;
    struct structure_site_list *sites;
    struct structure_taken *taken;
    size_t taken_count;
    struct structure_typing typing;
};

struct structure_bfs {
    size_t *seen;
    size_t *previous;
    size_t *queue;
    size_t stamp;
    size_t count;
};

bool structure_is_binary(const struct structure *structure);
struct structure_resolved {
    size_t node;
    const struct structure_key *keys;
    size_t count;
};

struct structure_resolved structure_resolve(const struct structure_model *model, struct text target, size_t module);
size_t structure_resolved_at(const struct structure_resolved *resolved, size_t index);
size_t structure_node_of(const struct structure_model *model, struct text key, size_t module);
void structure_build_model(struct structure_model *model, const struct structure_set *set);
void structure_build_graph(struct structure_model *model);
size_t structure_edge_count(const struct structure_model *model);

void structure_bfs_start(struct arena *arena, size_t node_count, struct structure_bfs *bfs);
void structure_bfs_run(const struct structure_model *model, struct structure_bfs *bfs, size_t source);
bool structure_bfs_seen(const struct structure_bfs *bfs, size_t node);
struct json_value *structure_path_names(const struct structure_model *model, const struct structure_bfs *bfs, size_t target);
void structure_recursion_findings(struct structure_model *model);
bool structure_function_findings(struct structure_model *model);
void structure_file_findings(struct structure_model *model);
void structure_test_findings(struct structure_model *model, const struct structure_set *set);
void structure_build_sites(struct structure_model *model);
void structure_build_taken(struct structure_model *model);
bool structure_build_typing(struct structure_model *model);
bool structure_indirect_findings(struct structure_model *model);
void structure_library_findings(struct structure_model *model);
void structure_fallback_findings(struct structure_model *model);
struct json_value *structure_metadata(struct structure_model *model);
struct json_value *structure_library_callbacks(struct structure_model *model);
struct json_value *structure_site_texts(struct structure_model *model, size_t node);

int structure_line_compare(const struct json_value *left, const struct json_value *right);
struct text structure_where(struct arena *arena, struct text file, const struct json_value *line);
struct json_value *structure_finding(struct structure_model *model, const char *rule, enum severity severity);
void structure_put(struct structure_model *model, struct json_value *finding, const char *key, struct text value);
void structure_put_value(struct structure_model *model, struct json_value *finding, const char *key, struct json_value *value);
void structure_put_who(struct structure_model *model, struct json_value *finding, size_t node);

#endif
