#ifndef RIGOR_STRUCTURE_DATA_H
#define RIGOR_STRUCTURE_DATA_H

#include "facts.h"
#include "pycheck.h"

struct structure_fact {
    struct text file;
    struct json_value *line;
    struct text kind;
    struct text name;
    struct text from;
    struct text target;
    struct text scope;
    struct text linkage;
    bool flag;
};

struct structure_facts {
    struct structure_fact *items;
    size_t count;
};

struct structure_site {
    struct text target;
    struct text file;
    struct json_value *line;
    const struct text *type;
};

struct structure_sites {
    struct structure_site *items;
    size_t count;
};

struct structure_conversion {
    struct text file;
    struct json_value *line;
    struct text kind;
    struct text *types;
    size_t type_count;
    bool typed;
};

struct structure_conversions {
    struct structure_conversion *items;
    size_t count;
    bool present;
};

struct structure_call {
    struct text target;
    bool fp_args;
};

struct structure_vendor {
    struct text target;
    struct text lib;
    struct text *passes;
    size_t pass_count;
    bool opaque;
    struct json_value *line;
};

struct structure_function {
    struct text name;
    struct text key;
    struct text file;
    struct json_value *line;
    struct json_value *end_line;
    struct json_value *body_lines;
    bool split;
    bool macro;
    struct json_value *params;
    struct json_value *nesting;
    struct json_value *cyclomatic;
    struct json_value *statements;
    struct structure_call *calls;
    size_t call_count;
    struct structure_vendor *vendor;
    size_t vendor_count;
    struct structure_sites indirect;
    struct structure_sites refs;
    const struct text *type;
    struct structure_conversions conversions;
    struct structure_facts pointer_casts;
    struct structure_facts int_casts;
    struct structure_facts unions;
    struct structure_facts side_effects;
    struct structure_facts plain_chars;
};

struct structure_file {
    struct text path;
    struct json_value *lines;
    struct json_value *bytes;
    struct json_value *longest_line;
};

struct structure_unit {
    struct text src;
    struct structure_file *files;
    size_t file_count;
    struct structure_function *functions;
    size_t function_count;
    struct structure_sites refs;
    struct structure_conversions conversions;
    struct structure_facts pointer_casts;
    struct structure_facts unions;
    struct structure_facts names;
    struct structure_facts declared_types;
    struct text *gate_files;
    size_t gate_file_count;
    struct structure_facts int_casts;
    struct structure_facts catalogs;
    struct structure_facts catalog_casts;
};

struct structure {
    struct text label;
    struct text kind;
    struct text_set deps;
    struct text *srcs;
    size_t src_count;
    struct structure_unit *units;
    size_t unit_count;
    size_t position;
};

struct structure_set {
    struct structure *items;
    size_t count;
};

struct structure_keeper {
    struct arena *arena;
    const struct text **slots;
    size_t capacity;
    size_t count;
    struct json_value **numbers;
};

void structure_keeper_open(struct structure_keeper *keeper, struct arena *arena);
void structure_keep(struct structure_keeper *keeper, const struct structure *parsed, struct structure *kept);
void structure_keep_failure(struct structure_keeper *keeper, struct failure *failure);

bool structure_load_directory(struct arena *arena, const char *directory, struct structure_set *set, struct failure *failure);
const struct structure *structure_find(const struct structure_set *set, struct text label);
bool structure_is_exempt(const struct structure *structure);
bool structure_is_test_only(const struct structure *structure);

bool structure_text(const struct facts_reader *reader, const struct json_value *value, const char *what, struct text *text);
bool structure_boolean(const struct facts_reader *reader, const struct json_value *value, const char *what, bool *truth);
bool structure_list(const struct facts_reader *reader, const struct json_value *value, const char *what);
bool structure_exact(const struct facts_reader *reader, const struct json_value *object, struct name_list keys, const char *what);
struct key_spec {
    struct name_list required;
    struct name_list optional;
    const char *what;
};

bool structure_optional(const struct facts_reader *reader, const struct json_value *object, const struct key_spec *spec);
bool structure_type(const struct facts_reader *reader, struct json_value *value, const char *what, const struct text **type);
bool structure_records(const struct facts_reader *reader, const struct json_value *value, const char *kind, struct structure_facts *facts);
bool structure_sites(const struct facts_reader *reader, const struct json_value *value, bool reference, struct structure_sites *sites);
bool structure_conversions(const struct facts_reader *reader, const struct json_value *value, struct structure_conversions *found);
bool structure_parse_unit(const struct facts_reader *reader, const struct json_value *unit, struct structure_unit *parsed);
bool structure_parse_function(const struct facts_reader *reader, const struct json_value *entry, struct structure_function *parsed);

#endif
