#include "events.h"

#include "buffer.h"

struct text events_joined(struct arena *arena, struct text first, const char *between, struct text second)
{
    struct buffer joined;
    buffer_start(&joined, arena);
    buffer_add_text(&joined, first);
    buffer_add_string(&joined, between);
    buffer_add_text(&joined, second);
    return buffer_text(&joined);
}

struct text events_kind_detail(struct arena *arena, struct text name, size_t kind)
{
    struct buffer detail;
    buffer_start(&detail, arena);
    buffer_add_text(&detail, name);
    buffer_add_string(&detail, " kind ");
    buffer_add_unsigned(&detail, kind);
    return buffer_text(&detail);
}

static bool catalog_of(struct events_place *place, struct text name, const struct events_catalog **catalog)
{
    enum events_catalog_state state = events_catalog_named(place->world, name, catalog);
    if (state == EVENTS_CATALOG_MISSING) {
        events_unreadable(place, "catalog-missing", name);
    } else if (state == EVENTS_CATALOG_FAULTY) {
        events_unreadable(place, "catalog-faulty", name);
    }
    place->unreadable = place->unreadable || state == EVENTS_CATALOG_MISSING || state == EVENTS_CATALOG_FAULTY;
    return state != EVENTS_CATALOG_BROKEN;
}

static bool scope_taken(const struct events_system *system, size_t subsystem)
{
    bool taken = false;
    for (size_t earlier = 0; earlier < subsystem; earlier++) {
        taken = taken || system->subsystems[earlier].catalog->scope == system->subsystems[subsystem].catalog->scope;
    }
    return taken;
}

static void check_scope(struct events_place *place, const struct events_system *system, size_t subsystem)
{
    const struct events_subsystem *read = &system->subsystems[subsystem];
    size_t scope = read->catalog->scope;
    if (scope < EVENTS_SCOPE_FIRST_SUBSYSTEM || scope > EVENTS_SCOPE_LAST_SUBSYSTEM) {
        events_unreadable(place, "catalog-scope", read->catalog_name);
        place->unreadable = true;
    } else if (scope_taken(system, subsystem)) {
        events_unreadable(place, "scope-taken", read->catalog_name);
        place->unreadable = true;
    }
}

static bool foreign_catalog(struct events_place *place, struct events_system *system)
{
    if (system->foreign_name.bytes == NULL) {
        return true;
    }
    if (!catalog_of(place, system->foreign_name, &system->foreign)) {
        return false;
    }
    if (system->foreign != NULL && system->foreign->scope != EVENTS_SCOPE_FOREIGN) {
        events_unreadable(place, "catalog-scope", system->foreign_name);
        place->unreadable = true;
    }
    return true;
}

bool events_build_catalogs(struct events_place *place, struct events_system *system)
{
    bool good = true;
    for (size_t index = 0; good && index < system->subsystem_count; index++) {
        struct events_subsystem *subsystem = &system->subsystems[index];
        good = catalog_of(place, subsystem->catalog_name, &subsystem->catalog);
    }
    for (size_t index = 0; good && !place->unreadable && index < system->subsystem_count; index++) {
        check_scope(place, system, index);
    }
    return good && foreign_catalog(place, system);
}

static const struct events_module *module_of(const struct events_document *document, struct text object)
{
    for (size_t index = 0; index < document->module_count; index++) {
        if (text_equal(document->modules[index].object, object)) {
            return &document->modules[index];
        }
    }
    return NULL;
}

static size_t listed_at(const struct events_catalog *catalog, struct text name)
{
    for (size_t index = 0; catalog != NULL && index < catalog->count; index++) {
        if (text_equal(catalog->entries[index].name, name)) {
            return index;
        }
    }
    return EVENTS_KIND_LIMIT;
}

static size_t default_kind(const struct events_system *system, const struct events_instance *instance, struct text entry)
{
    size_t index = EVENTS_KIND_LIMIT;
    if (instance->subsystem < system->subsystem_count) {
        const struct events_catalog *catalog = system->subsystems[instance->subsystem].catalog;
        index = listed_at(catalog, entry);
        if (index != EVENTS_KIND_LIMIT) {
            return catalog->scope * EVENTS_SCOPE_KINDS + index;
        }
    }
    index = listed_at(system->foreign, entry);
    return index == EVENTS_KIND_LIMIT ? EVENTS_KIND_LIMIT : EVENTS_SCOPE_FOREIGN * EVENTS_SCOPE_KINDS + index;
}

static size_t first_bind(const struct events_instance *instance, size_t slot)
{
    for (size_t index = 0; index < instance->bind_count; index++) {
        if (instance->binds[index].slot == slot) {
            return instance->binds[index].kind;
        }
    }
    return EVENTS_KIND_LIMIT;
}

static void resolve_slot(struct events_place *place, const struct events_system *system, struct events_instance *instance, size_t slot)
{
    struct text entry = instance->module->slots[slot];
    instance->primary[slot] = first_bind(instance, slot);
    if (instance->primary[slot] != EVENTS_KIND_LIMIT || entry.bytes == NULL) {
        return;
    }
    instance->primary[slot] = default_kind(system, instance, entry);
    if (instance->primary[slot] == EVENTS_KIND_LIMIT) {
        struct arena *arena = place->world->context->arena;
        events_unreadable(place, "slot-unresolved", events_joined(arena, instance->module->name, " ", entry));
        place->unreadable = true;
    }
}

static void check_binds(struct events_place *place, const struct events_instance *instance)
{
    struct arena *arena = place->world->context->arena;
    for (size_t index = 0; index < instance->bind_count; index++) {
        const struct events_bind *bind = &instance->binds[index];
        if (bind->slot >= instance->module->slot_count) {
            events_unreadable(place, "bind-past-slots", instance->module->name);
            place->unreadable = true;
        } else if (events_kind_entry(place, bind->kind) == NULL) {
            events_unreadable(place, "kind-unknown", events_kind_detail(arena, instance->module->name, bind->kind));
            place->unreadable = true;
        }
    }
}

static void build_instance(struct events_place *place, struct events_system *system, struct events_instance *instance)
{
    instance->module = module_of(place->document, instance->module_object);
    if (instance->module == NULL) {
        events_unreadable(place, "module-missing", instance->module_object);
        place->unreadable = true;
        return;
    }
    instance->primary = events_zeroed(place->world->context->arena, instance->module->slot_count, sizeof *instance->primary);
    check_binds(place, instance);
    for (size_t slot = 0; !place->unreadable && slot < instance->module->slot_count; slot++) {
        resolve_slot(place, system, instance, slot);
    }
}

void events_build_instances(struct events_place *place, struct events_system *system)
{
    for (size_t index = 0; !place->unreadable && index < system->instance_count; index++) {
        build_instance(place, system, &system->instances[index]);
    }
}
