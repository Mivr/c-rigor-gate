#include "events.h"

struct ref_builder {
    struct events_place *place;
    struct events_system *system;
    size_t instance;
};

static size_t instance_capacity(const struct events_instance *instance)
{
    const struct events_module *module = instance->module;
    size_t kinds = instance->bind_count + 1;
    size_t total = module->handler_count * kinds;
    for (size_t index = 0; index < module->handler_count; index++) {
        total += module->handlers[index].emit_count;
    }
    for (size_t index = 0; index < module->selector_count; index++) {
        total += module->selectors[index].fold_count * kinds;
    }
    return total;
}

static void add_ref(struct ref_builder *builder, enum events_form form, size_t kind, size_t row)
{
    struct events_ref ref = {form, kind, builder->instance, row, 1};
    builder->system->refs[builder->system->ref_count++] = ref;
}

static bool known(struct ref_builder *builder, size_t kind)
{
    if (events_kind_entry(builder->place, kind) != NULL) {
        return true;
    }
    struct text module = builder->system->instances[builder->instance].module->name;
    events_unreadable(builder->place, "kind-unknown", events_kind_detail(builder->place->world->context->arena, module, kind));
    builder->place->unreadable = true;
    return false;
}

static size_t slot_of(struct ref_builder *builder, size_t kind, const char *open_form)
{
    const struct events_instance *instance = &builder->system->instances[builder->instance];
    size_t slot = kind % EVENTS_SCOPE_KINDS;
    const char *form = slot >= instance->module->slot_count ? "slot-unknown" : open_form;
    if (slot < instance->module->slot_count && instance->primary[slot] != EVENTS_KIND_LIMIT) {
        return slot;
    }
    if (form != NULL) {
        events_unreadable(builder->place, form, events_kind_detail(builder->place->world->context->arena, instance->module->name, kind));
        builder->place->unreadable = true;
    }
    return EVENTS_KIND_LIMIT;
}

static void add_further(struct ref_builder *builder, enum events_form form, size_t slot, size_t row)
{
    const struct events_instance *instance = &builder->system->instances[builder->instance];
    bool first = true;
    for (size_t index = 0; index < instance->bind_count; index++) {
        if (instance->binds[index].slot != slot) {
            continue;
        }
        if (!first) {
            add_ref(builder, form, instance->binds[index].kind, row);
        }
        first = false;
    }
}

static void add_consumer(struct ref_builder *builder, enum events_form form, size_t kind, size_t row)
{
    if (events_scope_of(kind) != EVENTS_SCOPE_SLOT) {
        if (known(builder, kind)) {
            add_ref(builder, form, kind, row);
        }
        return;
    }
    size_t slot = slot_of(builder, kind, "open-slot");
    if (slot != EVENTS_KIND_LIMIT) {
        add_ref(builder, form, builder->system->instances[builder->instance].primary[slot], row);
        add_further(builder, form, slot, row);
    }
}

static bool most_shaped(struct ref_builder *builder, const struct events_emit *emit)
{
    if (emit->most > 0 && emit->most < EVENTS_KIND_LIMIT) {
        return true;
    }
    struct text module = builder->system->instances[builder->instance].module->name;
    events_unreadable(builder->place, "emit-most", events_kind_detail(builder->place->world->context->arena, module, emit->kind));
    builder->place->unreadable = true;
    return false;
}

static void add_emit(struct ref_builder *builder, const struct events_emit *emit, size_t row)
{
    size_t kind = emit->kind;
    if (!most_shaped(builder, emit)) {
        return;
    }
    if (events_scope_of(kind) == EVENTS_SCOPE_SLOT) {
        size_t slot = slot_of(builder, kind, NULL);
        kind = slot == EVENTS_KIND_LIMIT ? EVENTS_KIND_LIMIT : builder->system->instances[builder->instance].primary[slot];
    } else if (!known(builder, kind)) {
        kind = EVENTS_KIND_LIMIT;
    }
    if (kind != EVENTS_KIND_LIMIT) {
        add_ref(builder, EVENTS_EMIT, kind, row);
        builder->system->refs[builder->system->ref_count - 1].most = emit->most;
    }
}

static void add_instance(struct ref_builder *builder)
{
    const struct events_module *module = builder->system->instances[builder->instance].module;
    for (size_t handler = 0; handler < module->handler_count; handler++) {
        add_consumer(builder, EVENTS_HANDLER, module->handlers[handler].kind, handler);
        for (size_t emit = 0; emit < module->handlers[handler].emit_count; emit++) {
            add_emit(builder, &module->handlers[handler].emits[emit], handler);
        }
    }
    for (size_t selector = 0; selector < module->selector_count; selector++) {
        for (size_t fold = 0; fold < module->selectors[selector].fold_count; fold++) {
            add_consumer(builder, EVENTS_FOLD, module->selectors[selector].folds[fold], selector);
        }
    }
}

static void check_kinds(struct events_place *place, const size_t *kinds, size_t count)
{
    for (size_t index = 0; index < count; index++) {
        if (events_kind_entry(place, kinds[index]) == NULL) {
            events_unreadable(place, "kind-unknown", events_kind_detail(place->world->context->arena, place->system->name, kinds[index]));
            place->unreadable = true;
        }
    }
}

void events_build_refs(struct events_place *place, struct events_system *system)
{
    size_t capacity = 0;
    for (size_t index = 0; index < system->instance_count; index++) {
        capacity += instance_capacity(&system->instances[index]);
    }
    system->refs = events_zeroed(place->world->context->arena, capacity, sizeof *system->refs);
    struct ref_builder builder = {place, system, 0};
    for (builder.instance = 0; builder.instance < system->instance_count; builder.instance++) {
        add_instance(&builder);
    }
    check_kinds(place, system->inputs, system->input_count);
    check_kinds(place, system->outlets, system->outlet_count);
}

static void check_end(struct events_place *place, size_t system, size_t kind)
{
    struct events_place end = *place;
    end.system = &place->application->systems[system];
    if (events_kind_entry(&end, kind) == NULL) {
        events_unreadable(place, "kind-unknown", events_kind_detail(place->world->context->arena, end.system->name, kind));
        place->unreadable = true;
    }
}

void events_build_routes(struct events_place *place)
{
    const struct events_application *application = place->application;
    for (size_t index = 0; index < application->route_count; index++) {
        const struct events_route *route = &application->routes[index];
        if (route->from >= application->system_count || route->into >= application->system_count || route->from == route->into) {
            events_unreadable(place, "route-ends", application->name);
            place->unreadable = true;
            continue;
        }
        check_end(place, route->from, route->from_kind);
        check_end(place, route->into, route->into_kind);
    }
}
