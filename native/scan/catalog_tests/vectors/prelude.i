# 1 "events.h"
# 1 "/usr/include/stdint.h" 1 3 4
typedef signed char int8_t;
typedef short int16_t;
typedef int int32_t;
typedef long int64_t;
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;
# 2 "events.h" 2
typedef enum { EV_U8 = 1, EV_U16, EV_U32, EV_U64, EV_I8, EV_I16, EV_I32, EV_I64, EV_CHAR } ev_scalar;
typedef enum { EV_PLAIN = 0, EV_RESERVED, EV_TAIL_PART, EV_TAIL_COUNT } ev_role;
typedef enum { EV_INTERNAL = 1, EV_EXTERNAL } ev_border;
typedef enum { EV_CONSUMED = 1, EV_RECORDED_ONLY } ev_use;
typedef enum { EV_TAIL_NONE = 0, EV_TAIL_TEXT, EV_TAIL_RECORDS } ev_tail_form;
typedef struct {
    const char *name;
    ev_scalar scalar;
    ev_role role;
    uint32_t offset;
    uint32_t count;
    _Bool bounded;
    int64_t low;
    int64_t high;
} ev_field;
typedef struct {
    const char *name;
    ev_border border;
    ev_use use;
    uint32_t fixed_bytes;
    const ev_field *fields;
    uint16_t field_count;
    ev_tail_form tail;
    uint32_t tail_max_bytes;
    uint32_t tail_record_bytes;
    const ev_field *tail_fields;
    uint16_t tail_field_count;
} ev_entry;
typedef struct ev_catalog ev_catalog;
struct ev_catalog {
    const char *name;
    uint16_t scope;
    const ev_entry *const *entries;
    uint16_t entry_count;
    const ev_catalog *const *libraries;
    uint16_t library_count;
};
# 1 "catalog.c"
