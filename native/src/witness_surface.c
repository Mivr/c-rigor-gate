#include "witness_scope.h"

#include "buffer.h"
#include "perf_bundle.h"
#include "pyrepr.h"
#include "pyvalue.h"

#include <string.h>

struct surface_state {
    struct judge_context *context;
    const struct scope_inputs *inputs;
    struct surface *surface;
    const struct json_value *edges;
    struct text_set names;
    unsigned *stamps;
    unsigned generation;
    struct text_set owners;
    struct regex label;
};

static bool no_deps(struct judge_context *context, const struct json_value *label)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "layout has no deps for ");
    pystr_value(&message, label);
    return judge_internal_error(context, buffer_text(&message));
}

static bool deps_cover(struct judge_context *context, const struct layout_set *set, const struct json_value *deps)
{
    for (size_t i = 0; i < set->members->count; i++) {
        const struct json_value *label = set->members->items[i];
        if (label->kind != JSON_STRING || json_get(deps, label->string) == NULL) {
            return no_deps(context, label);
        }
    }
    return true;
}

static bool check_layout(struct judge_context *context, const struct layout *layout)
{
    return deps_cover(context, &layout->libs, layout->deps) && deps_cover(context, &layout->binaries, layout->deps) &&
           deps_cover(context, &layout->tests, layout->deps);
}

static bool package_of(struct surface_state *state, const struct json_value *label, struct buffer *packages)
{
    if (label->kind != JSON_STRING || !regex_fullmatch(&state->label, label->string)) {
        struct buffer message;
        buffer_start(&message, state->context->arena);
        buffer_add_string(&message, "bad target label ");
        pyrepr_value(&message, label);
        return judge_internal_error(state->context, buffer_text(&message));
    }
    struct text package = mutants_plan_package(label->string);
    package.bytes += 2;
    package.length -= 2;
    buffer_add(packages, (const char *)&package, sizeof package);
    return true;
}

static bool set_packages(struct surface_state *state, const struct layout_set *set, struct buffer *packages)
{
    for (size_t i = 0; i < set->members->count; i++) {
        if (!package_of(state, set->members->items[i], packages)) {
            return false;
        }
    }
    return true;
}

static bool hashable_deps(struct judge_context *context, const struct json_value *deps)
{
    for (size_t i = 0; i < deps->count; i++) {
        const struct json_value *items = deps->members[i].value;
        for (size_t j = 0; j < items->count; j++) {
            if (!pyvalue_hashable(judge_access(context), items->items[j])) {
                return false;
            }
        }
    }
    return true;
}

static bool all_packages(struct surface_state *state, struct text_set *found)
{
    const struct layout *layout = state->inputs->layout;
    struct buffer packages;
    buffer_start(&packages, state->context->arena);
    if (!hashable_deps(state->context, layout->deps) || !set_packages(state, &layout->libs, &packages) ||
        !set_packages(state, &layout->binaries, &packages) || !set_packages(state, &layout->tests, &packages)) {
        return false;
    }
    for (size_t i = 0; i < layout->deps->count; i++) {
        const struct json_value *items = layout->deps->members[i].value;
        for (size_t j = 0; j < items->count; j++) {
            if (!package_of(state, items->items[j], &packages)) {
                return false;
            }
        }
    }
    text_set_build(state->context->arena, (const struct text *)(const void *)packages.bytes, packages.length / sizeof(struct text), found);
    return true;
}

static bool in_impl(const struct impl_map *map, struct path_parts parts)
{
    for (size_t i = 0; i < map->count; i++) {
        for (size_t j = 0; j < map->items[i].globs.count; j++) {
            if (glob_matches(&map->items[i].globs.globs[j], parts)) {
                return true;
            }
        }
    }
    return false;
}

static bool owner_of(const struct text_set *packages, struct text path, struct text *owner)
{
    for (size_t end = path.length; end > 0; end--) {
        struct text prefix = {path.bytes, end - 1};
        if (path.bytes[end - 1] == '/' && text_set_has(packages, prefix)) {
            *owner = prefix;
            return true;
        }
    }
    *owner = text_of("");
    return text_set_has(packages, *owner);
}

static void candidate_owners(struct surface_state *state, const struct text_set *packages)
{
    const struct text_set *changed = state->inputs->changed;
    struct text *owners = arena_allocate(state->context->arena, (changed->count + 1) * sizeof *owners);
    size_t count = 0;
    for (size_t i = 0; i < changed->count; i++) {
        struct text owner;
        if (!in_impl(state->inputs->map, glob_split_path(state->context->arena, changed->items[i])) &&
            owner_of(packages, changed->items[i], &owner)) {
            owners[count++] = owner;
        }
    }
    text_set_build(state->context->arena, owners, count, &state->owners);
}

static void push_items(struct buffer *stack, const struct json_value *items)
{
    for (size_t i = 0; items != NULL && i < items->count; i++) {
        buffer_add(stack, (const char *)&items->items[i], sizeof items->items[i]);
    }
}

static bool start_stack(struct surface_state *state, struct text module, struct buffer *stack)
{
    struct arena *arena = state->context->arena;
    struct text_list tests = mutants_plan_own_tests(arena, state->inputs->layout, &state->surface->index, module);
    for (size_t i = 0; i < tests.count; i++) {
        struct json_value *items = NULL;
        if (!pyaccess_key_text(judge_access(state->context), state->edges, tests.items[i], &items)) {
            return false;
        }
        push_items(stack, items);
    }
    return true;
}

static bool visit(struct surface_state *state, const struct json_value *label, struct buffer *stack, struct buffer *seen)
{
    struct pyaccess access = judge_access(state->context);
    if (!pyvalue_hashable(access, label)) {
        return false;
    }
    if (label->kind != JSON_STRING) {
        return pyaccess_no_attribute(access, label, "startswith");
    }
    size_t position = text_set_position(&state->names, label->string);
    if (state->stamps[position] == state->generation || !text_starts_with(label->string, text_of("//"))) {
        return true;
    }
    state->stamps[position] = state->generation;
    buffer_add(seen, (const char *)&position, sizeof position);
    push_items(stack, json_get(state->edges, label->string));
    return true;
}

static bool owned(const struct surface_state *state, struct text label)
{
    struct text package = mutants_plan_package(label);
    package.bytes += 2;
    package.length -= 2;
    return text_set_has(&state->owners, package);
}

static bool touched_by(const struct surface_state *state, struct text module, const struct buffer *seen)
{
    const size_t *positions = (const size_t *)(const void *)seen->bytes;
    const struct layout *layout = state->inputs->layout;
    for (size_t i = 0; i < seen->length / sizeof *positions; i++) {
        struct text label = state->names.items[positions[i]];
        bool kit = !text_equal(label, module) && text_set_has(&layout->libs.strings, label) && !text_set_has(state->inputs->judged, label);
        if (kit && owned(state, label)) {
            return true;
        }
    }
    return owned(state, module);
}

static bool module_surface(struct surface_state *state, size_t position)
{
    struct text module = state->surface->modules.items[position];
    struct buffer stack;
    struct buffer seen;
    buffer_start(&stack, state->context->arena);
    buffer_start(&seen, state->context->arena);
    state->generation++;
    if (!start_stack(state, module, &stack)) {
        return false;
    }
    while (stack.length > 0) {
        stack.length -= sizeof(const struct json_value *);
        const struct json_value *label = *(const struct json_value *const *)(const void *)(stack.bytes + stack.length);
        if (!visit(state, label, &stack, &seen)) {
            return false;
        }
    }
    state->surface->touched[position] = touched_by(state, module, &seen);
    return true;
}

static struct text_set edge_names(struct arena *arena, const struct json_value *edges)
{
    struct buffer names;
    buffer_start(&names, arena);
    for (size_t i = 0; i < edges->count; i++) {
        const struct json_value *items = edges->members[i].value;
        for (size_t j = 0; j < items->count; j++) {
            if (items->items[j]->kind == JSON_STRING) {
                buffer_add(&names, (const char *)&items->items[j]->string, sizeof(struct text));
            }
        }
    }
    struct text_set found;
    text_set_build(arena, (const struct text *)(const void *)names.bytes, names.length / sizeof(struct text), &found);
    return found;
}

bool witness_surface(struct judge_context *context, const struct scope_inputs *inputs, struct surface *surface)
{
    const struct layout *layout = inputs->layout;
    struct surface_state state = {.context = context, .inputs = inputs, .surface = surface};
    state.edges = layout->links != NULL ? layout->links : layout->deps;
    struct text_set packages;
    if (!check_layout(context, layout) || !bundle_label_pattern(context->arena, &state.label) || !all_packages(&state, &packages)) {
        return false;
    }
    candidate_owners(&state, &packages);
    surface->index = mutants_plan_test_index(context->arena, layout);
    surface->modules = text_set_join(context->arena, &layout->libs.strings, &layout->binaries.strings);
    surface->touched = arena_allocate(context->arena, (surface->modules.count + 1) * sizeof *surface->touched);
    state.names = edge_names(context->arena, state.edges);
    state.stamps = arena_allocate(context->arena, (state.names.count + 1) * sizeof *state.stamps);
    memset(state.stamps, 0, (state.names.count + 1) * sizeof *state.stamps);
    for (size_t i = 0; i < surface->modules.count; i++) {
        if (!module_surface(&state, i)) {
            return false;
        }
    }
    return true;
}
