#ifndef RIGOR_SCAN_WIRING_H
#define RIGOR_SCAN_WIRING_H

#include "catalog.h"

enum wiring_kind {
    WIRING_APPLICATION,
    WIRING_SYSTEM,
    WIRING_SYSTEMS,
    WIRING_SUBSYSTEMS,
    WIRING_INSTANCES,
    WIRING_BINDS,
    WIRING_KIND_REFS,
    WIRING_ROUTES,
    WIRING_MODULE,
    WIRING_HANDLERS,
    WIRING_EMITS,
    WIRING_FOLDS,
    WIRING_SELECTORS,
    WIRING_READS,
    WIRING_KINDS
};

enum { WIRING_MEMBER_LIMIT = 16 };

struct wiring_object {
    enum wiring_kind kind;
    struct text name;
    bool is_static;
    struct catalog_span body;
    size_t unit;
    size_t place;
};

struct wiring_scan {
    struct catalog_scan catalog;
    struct list objects;
    struct list modules_read;
    struct json_value *modules;
};

struct wiring_reader {
    struct wiring_scan *scan;
    const struct wiring_object *object;
    enum wiring_kind kind;
    struct catalog_span spans[WIRING_MEMBER_LIMIT];
    bool given[WIRING_MEMBER_LIMIT];
};

enum wiring_application_member { APPLICATION_NAME, APPLICATION_SYSTEMS, APPLICATION_SYSTEM_COUNT, APPLICATION_ROUTES, APPLICATION_ROUTE_COUNT };
enum wiring_system_member {
    SYSTEM_NAME,
    SYSTEM_SUBSYSTEMS,
    SYSTEM_SUBSYSTEM_COUNT,
    SYSTEM_FOREIGN,
    SYSTEM_SHARED,
    SYSTEM_SHARED_COUNT,
    SYSTEM_INPUTS,
    SYSTEM_INPUT_COUNT,
    SYSTEM_OUTLETS,
    SYSTEM_OUTLET_COUNT,
    SYSTEM_STEP_BYTES
};
enum wiring_subsystem_member { SUBSYSTEM_NAME, SUBSYSTEM_CATALOG, SUBSYSTEM_INSTANCES, SUBSYSTEM_INSTANCE_COUNT };
enum wiring_instance_member { INSTANCE_MODULE, INSTANCE_BINDS = 4, INSTANCE_BIND_COUNT };
enum wiring_bind_member { BIND_SLOT, BIND_KIND };
enum wiring_route_member { ROUTE_FROM, ROUTE_FROM_KIND, ROUTE_INTO, ROUTE_INTO_KIND };
enum wiring_module_member {
    MODULE_NAME,
    MODULE_HANDLERS,
    MODULE_HANDLER_COUNT,
    MODULE_READS,
    MODULE_READ_COUNT,
    MODULE_SELECTORS,
    MODULE_SELECTOR_COUNT,
    MODULE_SLOTS,
    MODULE_SLOT_COUNT
};
enum wiring_handler_member { HANDLER_KIND, HANDLER_EMITS = 4, HANDLER_EMIT_COUNT };
enum wiring_emit_member { EMIT_KIND, EMIT_MOST };
enum wiring_selector_member { SELECTOR_NAME, SELECTOR_FOLDS = 3, SELECTOR_FOLD_COUNT };

const char *wiring_type_word(enum wiring_kind kind);
size_t wiring_member_count(enum wiring_kind kind);
const char *wiring_member_name(enum wiring_kind kind, size_t member);
enum wiring_kind wiring_row_kind(enum wiring_kind kind);
void wiring_finding(struct wiring_scan *scan, const char *rule, struct text object, struct text detail);
void wiring_objects_find(struct wiring_scan *scan, size_t unit);
void wiring_forms_check(struct wiring_scan *scan, size_t unit);
void wiring_uses_check(struct wiring_scan *scan, size_t unit);
bool wiring_is_object_at(const struct wiring_scan *scan, size_t unit, size_t place);
const struct wiring_object *wiring_object_find(struct wiring_scan *scan, size_t unit, struct text name, enum wiring_kind kind);
struct text wiring_span_text(struct wiring_scan *scan, size_t unit, struct catalog_span span);
bool wiring_open(struct wiring_reader *reader, struct catalog_span body);
bool wiring_rows(struct wiring_scan *scan, const struct wiring_object *array, struct list *rows);
bool wiring_read_number(struct wiring_reader *reader, size_t member, unsigned long long limit, unsigned long long *value);
bool wiring_read_string(struct wiring_reader *reader, size_t member, struct text *value);
bool wiring_read_reference(struct wiring_reader *reader, size_t member, enum wiring_kind kind, const struct wiring_object **found);
struct wiring_array {
    const struct wiring_object *object;
    struct list rows;
};

bool wiring_read_array(struct wiring_reader *reader, size_t member, enum wiring_kind kind, struct wiring_array *array);
void wiring_confirm(struct wiring_reader *reader, size_t member, unsigned long long value);
bool wiring_scan_units(struct wiring_scan *scan, const struct text *units, size_t count);
bool wiring_slot_count(struct wiring_reader *reader, const struct wiring_object *array, size_t length);
struct wiring_reader *wiring_row_open(struct wiring_scan *scan, const struct wiring_array *array, size_t row);
struct wiring_reader *wiring_reader_new(struct wiring_scan *scan, const struct wiring_object *object, enum wiring_kind kind);
bool wiring_read_catalog(struct wiring_reader *reader, size_t member, struct text *name);
bool wiring_read_slots(struct wiring_reader *reader, size_t member, struct json_value **slots);
bool wiring_is_null(const struct wiring_reader *reader, size_t member);
struct json_value *wiring_module_json(struct wiring_scan *scan, const struct wiring_object *module);
struct json_value *wiring_application_json(struct wiring_scan *scan, const struct wiring_object *application);
void wiring_contract_checks(struct wiring_scan *scan, size_t unit);
struct json_value *wiring_document(struct wiring_scan *scan);

#endif
