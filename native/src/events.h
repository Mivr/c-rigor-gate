#ifndef RIGOR_EVENTS_H
#define RIGOR_EVENTS_H

#include "judge.h"

enum {
    EVENTS_SCOPE_KINDS = 4096,
    EVENTS_KIND_LIMIT = 65536,
    EVENTS_SCOPE_RUNTIME = 0,
    EVENTS_SCOPE_FIRST_SUBSYSTEM = 1,
    EVENTS_SCOPE_LAST_SUBSYSTEM = 5,
    EVENTS_SCOPE_SLOT = 14,
    EVENTS_SCOPE_FOREIGN = 15,
    EVENTS_KIND_REFUSED = 0,
    EVENTS_KIND_STARTED = 1,
    EVENTS_RECORD_BYTES = 48,
    EVENTS_RECEIVED_BYTES = 64,
    EVENTS_REFERENCE_BYTES = 72,
    EVENTS_REFUSAL_PAYLOAD_BYTES = 32,
    EVENTS_REFUSAL_BYTES = 80,
    EVENTS_ALIGN = 8
};

enum events_form { EVENTS_HANDLER, EVENTS_EMIT, EVENTS_FOLD };

struct events_entry {
    struct text name;
    struct text catalog;
    bool internal;
    bool recorded_only;
    unsigned long long record_bytes;
};

struct events_catalog {
    struct text name;
    size_t scope;
    struct events_entry *entries;
    size_t count;
};

struct events_emit {
    size_t kind;
    unsigned long long most;
};

struct events_handler {
    size_t kind;
    struct events_emit *emits;
    size_t emit_count;
};

struct events_selector {
    struct text name;
    size_t *folds;
    size_t fold_count;
};

struct events_module {
    struct text object;
    struct text name;
    struct events_handler *handlers;
    size_t handler_count;
    struct events_selector *selectors;
    size_t selector_count;
    struct text *reads;
    size_t read_count;
    struct text *slots;
    size_t slot_count;
};

struct events_bind {
    size_t slot;
    size_t kind;
};

struct events_instance {
    struct text module_object;
    const struct events_module *module;
    struct events_bind *binds;
    size_t bind_count;
    size_t subsystem;
    size_t *primary;
};

struct events_subsystem {
    struct text name;
    struct text catalog_name;
    const struct events_catalog *catalog;
};

struct events_ref {
    enum events_form form;
    size_t kind;
    size_t instance;
    size_t row;
    unsigned long long most;
};

struct events_system {
    struct text name;
    unsigned long long step_bytes;
    struct text foreign_name;
    const struct events_catalog *foreign;
    struct events_subsystem *subsystems;
    size_t subsystem_count;
    struct events_instance *instances;
    size_t instance_count;
    size_t *inputs;
    size_t input_count;
    size_t *outlets;
    size_t outlet_count;
    struct events_ref *refs;
    size_t ref_count;
};

struct events_route {
    size_t from;
    size_t from_kind;
    size_t into;
    size_t into_kind;
};

struct events_application {
    struct text name;
    struct events_system *systems;
    size_t system_count;
    struct events_route *routes;
    size_t route_count;
};

struct events_document {
    struct events_application *applications;
    size_t application_count;
    struct events_module *modules;
    size_t module_count;
    const struct json_value *findings;
};

struct events_world {
    struct judge_context *context;
    const struct json_value *scans;
    struct events_catalog *catalogs;
    size_t catalog_count;
    const struct events_catalog *runtime;
};

struct events_place {
    struct events_world *world;
    const struct events_document *document;
    bool unreadable;
    const struct events_application *application;
    const struct events_system *system;
};

struct events_reader {
    struct judge_context *context;
    const char *what;
};

void *events_zeroed(struct arena *arena, size_t count, size_t size);
bool events_refuse(struct judge_context *context, const char *what, const char *why);
bool events_shape(struct events_reader reader, const struct json_value *object, size_t keys);
bool events_list(struct events_reader reader, const struct json_value *object, const char *key, const struct json_value **list);
bool events_name(struct events_reader reader, const struct json_value *object, const char *key, struct text *name);
bool events_count(struct events_reader reader, const struct json_value *object, const char *key, unsigned long long *number);
bool events_kind(struct events_reader reader, const struct json_value *object, const char *key, size_t *kind);
bool events_read_modules(struct judge_context *context, const struct json_value *list, struct events_document *document);
bool events_read_applications(struct judge_context *context, const struct json_value *list, struct events_document *document);
bool events_read_catalog(struct judge_context *context, const struct json_value *scan, struct events_catalog *catalog);
enum events_catalog_state { EVENTS_CATALOG_READ, EVENTS_CATALOG_MISSING, EVENTS_CATALOG_FAULTY, EVENTS_CATALOG_BROKEN };
enum events_catalog_state events_catalog_named(struct events_world *world, struct text name, const struct events_catalog **catalog);
const struct events_entry *events_kind_entry(const struct events_place *place, size_t kind);
size_t events_scope_of(size_t kind);
size_t events_instance_scope(const struct events_system *system, const struct events_instance *instance);
struct json_value *events_finding(const struct events_place *place, const char *rule);
void events_put_kind(const struct events_place *place, struct json_value *finding, size_t kind);
void events_put_instance(const struct events_place *place, struct json_value *finding, size_t instance);
void events_put_number(const struct events_place *place, struct json_value *finding, const char *key, unsigned long long number);
void events_unreadable(const struct events_place *place, const char *form, struct text detail);
struct text events_joined(struct arena *arena, struct text first, const char *between, struct text second);
struct text events_kind_detail(struct arena *arena, struct text name, size_t kind);
bool events_build_catalogs(struct events_place *place, struct events_system *system);
void events_build_instances(struct events_place *place, struct events_system *system);
void events_build_refs(struct events_place *place, struct events_system *system);
void events_build_routes(struct events_place *place);
bool events_consumed(const struct events_system *system, size_t kind);
bool events_emitted(const struct events_system *system, size_t kind);
bool events_routed_from(const struct events_application *application, size_t system, size_t kind);
bool events_routed_into(const struct events_application *application, size_t system, size_t kind);
bool events_listed(const size_t *kinds, size_t count, size_t kind);
void events_check_crossings(const struct events_place *place);
void events_check_links(const struct events_place *place, size_t system);
void events_check_reads(const struct events_place *place);
void events_check_subscribers(const struct events_place *place, size_t system);
void events_check_routes(const struct events_place *place);
void events_check_bounds(const struct events_place *place, size_t system);
bool events_check(struct judge_context *context, const struct json_value *wirings, const struct json_value *scans);

#endif
