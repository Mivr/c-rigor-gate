#include "decoupling_iface.h"

#include "buffer.h"

#include <string.h>

static bool is_declared(const struct decoupling_config *config, const struct decoupling_target *target)
{
    return decoupling_is_library(target) && !decoupling_is_in(config, DECOUPLING_FAKE, target->label) &&
           (decoupling_is_in(config, DECOUPLING_CONTRACT, target->label) || decoupling_is_in(config, DECOUPLING_FROZEN, target->label));
}

struct decoupling_modules decoupling_frozen_modules(const struct decoupling_model *model, const struct decoupling_config *config)
{
    struct decoupling_modules found = {arena_allocate(model->arena, (model->count + 1) * sizeof *found.targets), 0};
    bool *shared = arena_allocate(model->arena, model->count + 1);
    memset(shared, 0, model->count + 1);
    for (size_t i = 0; i < model->count; i++) {
        const struct decoupling_target *target = &model->targets[i];
        for (size_t j = 0; j < decoupling_link_count(target); j++) {
            size_t link = target->links[j];
            if (link != decoupling_no_target && !text_equal(model->targets[link].package, target->package)) {
                shared[link] = true;
            }
        }
    }
    for (size_t i = 0; i < model->count; i++) {
        if (shared[i] && is_declared(config, &model->targets[i])) {
            found.targets[found.count++] = i;
        }
    }
    return found;
}

struct header_walk {
    struct decoupling_model *model;
    struct text_set own;
    bool *seen;
    struct buffer stack;
};

static void push(struct header_walk *walk, size_t header)
{
    buffer_add(&walk->stack, (const char *)&header, sizeof header);
}

static size_t pop(struct header_walk *walk)
{
    size_t header = 0;
    walk->stack.length -= sizeof header;
    memcpy(&header, walk->stack.bytes + walk->stack.length, sizeof header);
    return header;
}

static bool visit(struct header_walk *walk, size_t header)
{
    const struct decoupling_file *file = NULL;
    if (walk->seen[header]) {
        return true;
    }
    walk->seen[header] = true;
    if (!decoupling_includes_of(walk->model, walk->own.items[header], &file)) {
        return false;
    }
    for (size_t i = 0; file != NULL && i < file->include_count; i++) {
        size_t position = text_set_position(&walk->own, file->includes[i].path);
        if (position < walk->own.count) {
            push(walk, position);
        }
    }
    return true;
}

static void push_public(struct header_walk *walk, const struct decoupling_target *target)
{
    for (size_t i = 0; i < target->headers.count; i++) {
        if (!text_starts_with(target->headers.items[i], target->private_prefix)) {
            push(walk, text_set_position(&walk->own, target->headers.items[i]));
        }
    }
}

bool decoupling_frozen_headers(struct decoupling_model *model, size_t target, struct text_set *headers)
{
    const struct decoupling_target *module = &model->targets[target];
    struct header_walk walk = {model, {NULL, 0}, NULL, {NULL, NULL, 0, 0}};
    text_set_build(model->arena, module->headers.items, module->headers.count, &walk.own);
    walk.seen = arena_allocate(model->arena, walk.own.count + 1);
    memset(walk.seen, 0, walk.own.count + 1);
    buffer_start(&walk.stack, model->arena);
    push_public(&walk, module);
    while (walk.stack.length > 0) {
        if (!visit(&walk, pop(&walk))) {
            return false;
        }
    }
    *headers = (struct text_set){arena_allocate(model->arena, (walk.own.count + 1) * sizeof *headers->items), 0};
    for (size_t i = 0; i < walk.own.count; i++) {
        if (walk.seen[i]) {
            headers->items[headers->count++] = walk.own.items[i];
        }
    }
    return true;
}
