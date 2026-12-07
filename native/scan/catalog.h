#ifndef RIGOR_SCAN_CATALOG_H
#define RIGOR_SCAN_CATALOG_H

#include "catalog_chain.h"
#include "json.h"
#include "pytext.h"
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

enum catalog_scalar {
    SCALAR_NONE,
    SCALAR_U8,
    SCALAR_U16,
    SCALAR_U32,
    SCALAR_U64,
    SCALAR_I8,
    SCALAR_I16,
    SCALAR_I32,
    SCALAR_I64,
    SCALAR_CHAR,
    SCALAR_COUNT
};

enum catalog_role { ROLE_PLAIN, ROLE_RESERVED, ROLE_PART, ROLE_COUNT };

enum catalog_tail { TAIL_NONE, TAIL_TEXT, TAIL_RECORDS };

enum catalog_object_kind { OBJECT_FIELDS, OBJECT_ENTRY, OBJECT_ENTRIES, OBJECT_CATALOG, OBJECT_LIBRARIES, OBJECT_KINDS };

enum catalog_constant_state { CONSTANT_OPEN, CONSTANT_BUSY, CONSTANT_KNOWN, CONSTANT_BROKEN };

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

struct catalog_constant {
    struct text name;
    struct catalog_span value;
    size_t previous;
    enum catalog_constant_state state;
    struct catalog_number number;
};

struct catalog_object {
    enum catalog_object_kind kind;
    struct text name;
    bool is_static;
    struct catalog_span body;
    size_t unit;
    size_t place;
};

struct catalog_unit {
    struct catalog_source source;
    struct list layouts;
    struct list constants;
    struct list objects;
    size_t *depths;
    struct buffer checks;
    bool touched;
};

struct catalog_leaf {
    struct text path;
    enum catalog_scalar scalar;
    size_t count;
    size_t offset;
};

struct catalog_shape {
    struct text type;
    size_t unit;
    size_t size;
    size_t alignment;
    struct list leaves;
    bool readable;
    bool checked;
};

struct catalog_row {
    struct text name;
    enum catalog_scalar scalar;
    enum catalog_role role;
    unsigned long long offset;
    unsigned long long count;
    bool bounded;
    struct catalog_number low;
    struct catalog_number high;
    struct catalog_span layout;
    struct text member;
};

struct catalog_part {
    size_t unit;
    struct catalog_row *rows;
    size_t count;
    unsigned long long bytes;
    struct catalog_shape *shape;
};

struct catalog_entry {
    struct text name;
    const struct catalog_object *object;
    unsigned long long border;
    unsigned long long use;
    unsigned long long fixed_bytes;
    struct catalog_part fixed;
    struct catalog_part record;
    enum catalog_tail tail;
    unsigned long long tail_max;
    unsigned long long record_bytes;
    bool clean;
    struct text hash;
};

struct catalog_book {
    struct text name;
    unsigned long long scope;
    const struct catalog_object *object;
    struct catalog_entry **entries;
    size_t count;
    struct catalog_book **libraries;
    size_t library_count;
    bool clean;
};

struct catalog_scan {
    struct work work;
    struct catalog_unit *units;
    size_t unit_count;
    struct json_value *findings;
    struct text current;
    size_t current_index;
    struct list shapes;
    struct list entries;
    struct catalog_book *book;
};

enum { CATALOG_MEMBER_LIMIT = 16 };

struct catalog_place {
    struct catalog_scan *scan;
    size_t unit;
    struct catalog_span span;
};

struct catalog_reader {
    struct catalog_scan *scan;
    const struct catalog_object *object;
    size_t row;
    struct catalog_span spans[CATALOG_MEMBER_LIMIT];
    bool given[CATALOG_MEMBER_LIMIT];
};

enum {
    CATALOG_HEADER_BYTES = 32,
    CATALOG_EVENT_LIMIT = 65536,
    CATALOG_FIXED_LIMIT = 256,
    CATALOG_ALIGN = 8,
    CATALOG_ENTRY_LIMIT = 4095,
    CATALOG_SCAN_SCHEMA = 5,
    CATALOG_LIBRARY_LIMIT = 16,
    CATALOG_FIELD_LIMIT = 64,
    CATALOG_NAME_LIMIT = 47,
    CATALOG_SCOPE_LIBRARY = 16,
    CATALOG_SCOPE_FOREIGN = 15,
    CATALOG_SCOPE_LAST_SUBSYSTEM = 5
};

bool catalog_tokenize(struct work work, struct text bytes, struct catalog_source *source);
bool catalog_token_is(const struct catalog_source *source, size_t index, const char *spelling);
bool catalog_token_kind_is(const struct catalog_source *source, size_t index, enum catalog_token_kind kind);
size_t catalog_matching(const struct catalog_source *source, size_t open);
size_t catalog_depth_at(const struct catalog_source *source, size_t index);
void catalog_types_check(struct catalog_scan *scan, size_t unit);
bool catalog_is_attribute(const struct catalog_source *source, size_t index);

void catalog_split_list(struct arena *arena, const struct catalog_source *source, struct catalog_span within, struct list *parts);
void catalog_split_members(struct arena *arena, const struct catalog_source *source, struct catalog_span within, struct list *parts);
bool catalog_is_group(const struct catalog_source *source, struct catalog_span span, const char *open);
void catalog_layouts_find(struct catalog_scan *scan, size_t unit);
const struct catalog_layout *catalog_layout_named(struct catalog_scan *scan, size_t unit, struct text name);
struct text catalog_layout_type(struct arena *arena, const struct catalog_layout *layout);

bool catalog_number_read(struct text spelling, struct catalog_number *number);
int catalog_number_compare(struct catalog_number left, struct catalog_number right);
struct text catalog_number_text(struct arena *arena, struct catalog_number number);
bool catalog_number_add(struct catalog_number *sum, struct catalog_number left, struct catalog_number right);
bool catalog_number_multiply(struct catalog_number *product, struct catalog_number left, struct catalog_number right);
bool catalog_number_fits(struct catalog_number number, unsigned long long low_magnitude, unsigned long long high);
size_t catalog_scalar_bytes(enum catalog_scalar scalar);
bool catalog_scalar_signed(enum catalog_scalar scalar);
const char *catalog_scalar_name(enum catalog_scalar scalar);
enum catalog_scalar catalog_scalar_of_type(struct text type);
void catalog_scalar_bounds(enum catalog_scalar scalar, struct catalog_number *low, struct catalog_number *high);

void catalog_constants_find(struct catalog_scan *scan, size_t unit);
bool catalog_constant_value(struct catalog_scan *scan, size_t unit, struct text name, struct catalog_number *number);
bool catalog_evaluate(struct catalog_place place, struct catalog_number *number);
bool catalog_sizeof_type(struct catalog_place place, size_t *index, struct catalog_number *number);
bool catalog_offsetof(struct catalog_place place, size_t *index, struct catalog_number *number);
struct text catalog_span_text(struct arena *arena, const struct catalog_source *source, struct catalog_span span);

struct catalog_shape *catalog_shape_of(struct catalog_scan *scan, size_t unit, struct catalog_span type);
void catalog_shape_read(struct catalog_scan *scan, struct catalog_shape *shape, const struct catalog_layout *layout);
const struct catalog_leaf *catalog_leaf_named(const struct catalog_shape *shape, struct text path);

void catalog_objects_find(struct catalog_scan *scan, size_t unit);
const struct catalog_object *catalog_object_find(struct catalog_scan *scan, size_t unit, struct text name, enum catalog_object_kind kind);
bool catalog_reference(struct catalog_place place, enum catalog_object_kind kind, const struct catalog_object **found);

enum catalog_field_member { FIELD_NAME, FIELD_SCALAR, FIELD_ROLE, FIELD_OFFSET, FIELD_COUNT, FIELD_BOUNDED, FIELD_LOW, FIELD_HIGH };
enum catalog_entry_member {
    ENTRY_NAME,
    ENTRY_BORDER,
    ENTRY_USE,
    ENTRY_FIXED_BYTES,
    ENTRY_FIELDS,
    ENTRY_FIELD_COUNT,
    ENTRY_TAIL,
    ENTRY_TAIL_MAX_BYTES,
    ENTRY_TAIL_RECORD_BYTES,
    ENTRY_TAIL_FIELDS,
    ENTRY_TAIL_FIELD_COUNT
};
enum catalog_book_member { BOOK_NAME, BOOK_SCOPE, BOOK_ENTRIES, BOOK_ENTRY_COUNT, BOOK_LIBRARIES, BOOK_LIBRARY_COUNT };

bool catalog_reader_open(struct catalog_reader *reader, struct catalog_span body);
bool catalog_read_number(struct catalog_reader *reader, size_t member, struct catalog_number *number);
bool catalog_read_unsigned(struct catalog_reader *reader, size_t member, unsigned long long *value);
bool catalog_read_word(struct catalog_reader *reader, size_t member, unsigned *value);
bool catalog_read_string(struct catalog_reader *reader, size_t member, struct text *value);
bool catalog_read_pointer(struct catalog_reader *reader, size_t member, enum catalog_object_kind kind, const struct catalog_object **found);
bool catalog_read_count(struct catalog_reader *reader, size_t member, const struct catalog_object *array, size_t length);
bool catalog_value_is_null(const struct catalog_source *source, struct catalog_span span);
const char *catalog_member_name(const struct catalog_object *object, size_t member);
const char *catalog_type_word(enum catalog_object_kind kind);
void catalog_check_value(struct catalog_reader *reader, size_t member, struct catalog_number number);

void catalog_check_add(struct catalog_scan *scan, size_t unit, struct text expression, struct text subject);
void catalog_check_array(struct catalog_scan *scan, const struct catalog_object *object, size_t length);
void catalog_check_shape(struct catalog_scan *scan, struct catalog_shape *shape);
void catalog_check_contract(struct catalog_scan *scan, size_t unit);
void catalog_contract_form(struct catalog_scan *scan, size_t unit);

void catalog_rows_read(struct catalog_scan *scan, const struct catalog_object *array, struct catalog_part *part);
void catalog_part_check(struct catalog_scan *scan, struct catalog_part *part, bool in_tail);
struct catalog_entry *catalog_entry_read(struct catalog_scan *scan, const struct catalog_object *object);
void catalog_entry_rules(struct catalog_scan *scan, struct catalog_entry *entry);
void catalog_book_read(struct catalog_scan *scan, struct text name);
void catalog_book_rules(struct catalog_scan *scan, struct catalog_book *book, bool listed);

void catalog_finding(struct catalog_scan *scan, const char *rule, struct text field, struct text detail);
bool catalog_name_form(struct text name, size_t *words);
struct text catalog_entry_hash(struct arena *arena, const struct catalog_entry *entry);
struct text catalog_checked_unit(struct catalog_scan *scan, size_t unit, struct text bytes);
struct json_value *catalog_document(struct catalog_scan *scan, struct text name);
bool catalog_scan_units(struct catalog_scan *scan, struct text name, const struct text *units, size_t count);

#endif
