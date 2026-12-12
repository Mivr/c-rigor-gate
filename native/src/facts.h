#ifndef RIGOR_FACTS_H
#define RIGOR_FACTS_H

#include "failure.h"
#include "json.h"
#include "regex.h"
#include "text_set.h"

struct fact_site {
    struct text name;
    struct text file;
    struct json_value *line;
};

struct fact_sites {
    struct fact_site *items;
    size_t count;
};

struct data_object {
    struct text name;
    struct json_value *size;
    struct text section;
    bool local;
};

struct facts_unit {
    struct text name;
    struct text_set defined;
    struct text_set weak;
    struct text_set undefined;
    struct text_set mutable_symbols;
    struct fact_sites pragmas;
    struct fact_sites attributes;
    struct fact_sites identifiers;
    struct fact_sites gate_identifiers;
    struct fact_sites line_directives;
    struct fact_sites guards;
    struct fact_sites system_includes;
    struct fact_sites libc_calls;
    struct fact_sites stored;
    struct fact_sites escapes;
    struct data_object *data;
    size_t data_count;
};

struct facts {
    struct text label;
    struct text kind;
    struct text_set deps;
    struct text_set system_libs;
    struct facts_unit *units;
    size_t unit_count;
};

struct facts_set {
    struct facts *items;
    size_t count;
};

struct facts_patterns {
    struct regex label;
    struct regex symbol;
    struct regex stored;
    struct regex escape;
};

struct facts_reader {
    struct arena *arena;
    struct failure *failure;
    const char *path;
    struct facts_patterns patterns;
};

extern const char *const facts_system_libs[];
enum { FACTS_SYSTEM_LIB_COUNT = 4 };

bool facts_patterns_compile(struct arena *arena, struct facts_patterns *patterns);
bool facts_fail(const struct facts_reader *reader, const char *why);
bool facts_fail_text(const struct facts_reader *reader, struct text why);
bool facts_fail_repr(const struct facts_reader *reader, const char *why, const struct json_value *value);
bool facts_fail_with(const struct facts_reader *reader, const char *what, const char *why);
bool facts_fail_path(const struct facts_reader *reader, const char *before, const char *after);
bool facts_is_number(const struct json_value *value);
bool facts_natural(const struct facts_reader *reader, struct json_value *value, const char *what, struct json_value **number);
bool facts_strings(const struct facts_reader *reader, const struct json_value *value, const char *what, struct text_set *set);
bool facts_label_strings(const struct facts_reader *reader, const struct json_value *value, const char *what, struct text_set *set);
bool facts_parse_unit(const struct facts_reader *reader, const struct json_value *unit, struct facts_unit *parsed);
bool facts_parse_json(const struct facts_reader *reader, struct text bytes, struct json_value **document);
bool facts_parse_bytes(const struct facts_reader *reader, struct text bytes, struct facts *facts);
bool facts_load_directory(struct arena *arena, const char *directory, struct facts_set *set, struct failure *failure);
const struct facts *facts_find(const struct facts_set *set, struct text label);
struct text_set facts_exports(struct arena *arena, const struct facts *facts);
bool facts_load_symbol_list(struct arena *arena, const char *path, struct text_set *symbols, struct failure *failure);
bool fact_site_equal(const struct fact_site *left, const struct fact_site *right);
int fact_site_compare(const struct fact_site *left, const struct fact_site *right);

#endif
