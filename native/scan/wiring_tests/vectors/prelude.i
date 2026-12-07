# 1 "ev_contract.h"
typedef int int32_t;
typedef unsigned char uint8_t;
typedef unsigned short uint16_t;
typedef unsigned int uint32_t;
typedef unsigned long uint64_t;
typedef enum { EV_U8 = 1, EV_U16, EV_U32, EV_U64, EV_I8, EV_I16, EV_I32, EV_I64, EV_CHAR } ev_scalar;
typedef enum { EV_PLAIN = 0, EV_RESERVED, EV_TAIL_PART, EV_TAIL_COUNT } ev_role;
typedef enum { EV_INTERNAL = 1, EV_EXTERNAL } ev_border;
typedef enum { EV_CONSUMED = 1, EV_RECORDED_ONLY } ev_use;
typedef enum { EV_TAIL_NONE = 0, EV_TAIL_TEXT, EV_TAIL_RECORDS } ev_tail_form;
enum { EV_SCOPE_KINDS = 4096, EV_SCOPE_SLOT = 14, EV_SCOPE_FOREIGN = 15, EV_KIND_STEP_REFUSED = 0, EV_KIND_STARTED = 1 };
typedef struct {
    const char *name;
    ev_scalar scalar;
    ev_role role;
    uint32_t offset;
    uint32_t count;
    _Bool bounded;
    long low;
    long high;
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
typedef void (*ev_handle_fn)(const void *view, const void *payload, void *out);
typedef void (*ev_fold_fn)(void *state, const void *payload);
typedef struct ev_emit {
    uint16_t kind;
    uint16_t most;
    const ev_entry *entry;
} ev_emit;
typedef struct ev_handler {
    uint16_t kind;
    uint32_t least;
    const ev_entry *entry;
    ev_handle_fn handle;
    const ev_emit *emits;
    uint16_t emit_count;
} ev_handler;
typedef struct ev_fold {
    uint16_t kind;
    uint32_t least;
    const ev_entry *entry;
    ev_fold_fn fold;
} ev_fold;
typedef struct ev_read {
    const char *selector;
    uint32_t bytes;
} ev_read;
typedef struct ev_selector {
    const char *name;
    uint32_t offset;
    uint32_t bytes;
    const ev_fold *folds;
    uint16_t fold_count;
} ev_selector;
typedef struct ev_module {
    const char *name;
    const ev_handler *handlers;
    uint16_t handler_count;
    const ev_read *reads;
    uint16_t read_count;
    const ev_selector *selectors;
    uint16_t selector_count;
    const ev_entry *const *slots;
    uint16_t slot_count;
    uint32_t state_bytes;
    uint32_t scratch_bytes;
} ev_module;
typedef struct ev_bind {
    uint16_t slot;
    uint16_t kind;
} ev_bind;
typedef struct ev_instance {
    const ev_module *module;
    void *state;
    const void *initial;
    uint32_t state_bytes;
    const ev_bind *binds;
    uint16_t bind_count;
} ev_instance;
typedef struct ev_subsystem {
    const char *name;
    const ev_catalog *catalog;
    const ev_instance *instances;
    uint16_t instance_count;
} ev_subsystem;
typedef struct ev_kind_ref {
    uint16_t kind;
    const ev_entry *entry;
} ev_kind_ref;
typedef struct ev_system {
    const char *name;
    const ev_subsystem *subsystems;
    uint16_t subsystem_count;
    const ev_catalog *foreign;
    const ev_instance *shared;
    uint16_t shared_count;
    const ev_kind_ref *inputs;
    uint16_t input_count;
    const ev_kind_ref *outlets;
    uint16_t outlet_count;
    uint32_t step_bytes;
    uint32_t inbox_bytes;
    uint32_t inbox_inputs;
} ev_system;
typedef struct ev_route {
    uint16_t from;
    uint16_t from_kind;
    uint16_t into;
    uint16_t into_kind;
    const ev_entry *entry;
    _Bool backfill;
} ev_route;
typedef struct ev_application {
    const char *name;
    const ev_system *const *systems;
    uint16_t system_count;
    const ev_route *routes;
    uint16_t route_count;
} ev_application;
enum { TILL_SCAN = 1 * EV_SCOPE_KINDS + 0, TILL_PRICED = 1 * EV_SCOPE_KINDS + 1, SHOP_FOREIGN_CHARGE = EV_SCOPE_FOREIGN * EV_SCOPE_KINDS + 0,
       SHOP_FOREIGN_CHARGED = EV_SCOPE_FOREIGN * EV_SCOPE_KINDS + 1, LEDGER_CHARGE = 1 * EV_SCOPE_KINDS + 0, LEDGER_CHARGED = 1 * EV_SCOPE_KINDS + 1,
       AUDIT_SLOT_PRICED = EV_SCOPE_SLOT * EV_SCOPE_KINDS + 0 };
extern const ev_system shop_system;
extern const ev_system bank_system;
