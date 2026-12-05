#ifndef RIGOR_SCAN_CATALOG_H
#define RIGOR_SCAN_CATALOG_H

#include "json.h"
#include "text_set.h"
#include "work.h"

enum catalog_token_kind { CATALOG_NAME, CATALOG_NUMBER, CATALOG_STRING, CATALOG_CHARACTER, CATALOG_MARK };

struct catalog_token {
    enum catalog_token_kind kind;
    struct text text;
    size_t line;
    bool system;
};

struct catalog_source {
    struct catalog_token *tokens;
    size_t count;
};

struct catalog_span {
    size_t start;
    size_t end;
};

struct catalog_number {
    bool negative;
    unsigned long long magnitude;
};

struct catalog_layout {
    struct text name;
    size_t start;
    size_t body;
    size_t end;
    bool has_attribute;
    bool is_union;
    bool file_scope;
    bool is_tag;
};

struct catalog_field {
    struct text name;
    struct text element;
    struct text spelling;
    size_t element_size;
    size_t alignment;
    size_t count;
    size_t offset;
    size_t size;
    bool is_tail;
    bool is_array;
    bool is_record;
};

struct catalog_range {
    struct text field;
    struct catalog_number low;
    struct catalog_number high;
};

struct catalog_row {
    struct text name;
    struct text layout;
    bool external;
    bool has_external;
    bool has_tail_max;
    unsigned long long tail_max;
    struct list ranges;
    struct text tail_kind;
    struct text tail_record;
    struct text tail_count;
};

struct catalog_entry {
    struct catalog_row row;
    struct list fields;
    size_t fixed_size;
    size_t alignment;
    bool is_record;
    struct text layout_type;
    struct catalog_entry *record;
    struct text hash;
    struct text chain;
};

struct catalog_scan {
    struct work work;
    struct catalog_source source;
    struct list layouts;
    struct list entries;
    struct json_value *findings;
    struct text current;
    size_t current_index;
    struct text_set names;
    bool *seen;
    bool inner_walk;
    struct text descriptor;
    struct catalog_entry *record;
};

enum { CATALOG_HEADER_BYTES = 32, CATALOG_EVENT_LIMIT = 65536, CATALOG_INDEX_LIMIT = 65536 };

bool catalog_tokenize(struct work work, struct text bytes, struct catalog_source *source);
bool catalog_token_is(const struct catalog_source *source, size_t index, const char *spelling);
bool catalog_token_kind_is(const struct catalog_source *source, size_t index, enum catalog_token_kind kind);
size_t catalog_matching(const struct catalog_source *source, size_t open);
void catalog_split(struct catalog_scan *scan, struct catalog_span within, const char *separator, struct list *parts);
bool catalog_is_group(const struct catalog_source *source, struct catalog_span span, const char *open);
bool catalog_number_read(struct text spelling, struct catalog_number *number);
int catalog_number_compare(struct catalog_number left, struct catalog_number right);
struct text catalog_number_text(struct arena *arena, struct catalog_number number);
bool catalog_element_size(struct text name, size_t *size);
void catalog_element_bounds(struct text name, struct catalog_number *low, struct catalog_number *high);
bool catalog_is_attribute(const struct catalog_source *source, size_t index);
void catalog_layouts_find(struct catalog_scan *scan);
const struct catalog_layout *catalog_layout_named(struct catalog_scan *scan, struct text name);
bool catalog_literal_number(struct catalog_scan *scan, struct catalog_span span, struct catalog_number *number);
bool catalog_literal_string(struct catalog_scan *scan, struct catalog_span span, struct text *value);
void catalog_rows_read(struct catalog_scan *scan);
struct text catalog_row_name(struct catalog_scan *scan, struct catalog_span span);
void catalog_row_read(struct catalog_scan *scan, struct catalog_span span, struct catalog_row *row);
void catalog_ranges_read(struct catalog_scan *scan, struct catalog_span span, struct catalog_row *row);
void catalog_fields_read(struct catalog_scan *scan, const struct catalog_layout *layout, struct catalog_entry *entry);
void catalog_layout_measure(struct catalog_scan *scan, struct catalog_entry *entry);
void catalog_ranges_check(struct catalog_scan *scan, const struct catalog_entry *entry);
void catalog_finding(struct catalog_scan *scan, const char *rule, struct text field, struct text detail);
struct text catalog_entry_hash(struct arena *arena, const struct catalog_entry *entry);
struct text catalog_chain_start(struct arena *arena, struct text scope);
struct text catalog_chain_next(struct arena *arena, struct text previous, struct text entry_hash);
struct json_value *catalog_entry_json(struct arena *arena, const struct catalog_entry *entry, size_t index);
void catalog_types_check(struct catalog_scan *scan);
void catalog_record_read(struct catalog_scan *scan, struct catalog_entry *entry);
bool catalog_record_declaration(struct catalog_scan *scan, struct catalog_span span, struct catalog_entry *entry);
void catalog_tail_check(struct catalog_scan *scan, const struct catalog_entry *entry);
struct text catalog_layout_type(struct arena *arena, const struct catalog_layout *layout);
size_t catalog_depth_at(const struct catalog_source *source, size_t index);
bool catalog_scan_text(struct work work, struct text scope, struct text bytes, struct json_value **document);

#endif
