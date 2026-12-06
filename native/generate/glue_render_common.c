#include "glue_render.h"

#include "glue_words.h"

void glue_add_prefix(struct glue_text text, const char *after)
{
    buffer_add_text(text.out, text.module->prefix);
    buffer_add_string(text.out, after);
}

void glue_add_line(struct glue_text text, const char *first, struct text middle, const char *last)
{
    buffer_add_string(text.out, first);
    buffer_add_text(text.out, middle);
    buffer_add_string(text.out, last);
}

void glue_add_kind(struct glue_text text, const struct glue_use *use)
{
    glue_add_upper(text.out, text.module->prefix);
    if (use->slot != NULL) {
        buffer_add_string(text.out, "_SLOT_");
        glue_add_upper(text.out, use->slot->name);
        return;
    }
    buffer_add_string(text.out, "_KIND_");
    glue_add_upper(text.out, glue_entry_word(text.module, use->entry));
}

void glue_add_count(struct glue_text text, const char *field, struct text table, const char *separator)
{
    buffer_add_byte(text.out, '.');
    buffer_add_string(text.out, field);
    glue_add_line(text, "s = ", table, separator);
    buffer_add_byte(text.out, '.');
    buffer_add_string(text.out, field);
    glue_add_line(text, "_count = sizeof ", table, " / sizeof ");
    buffer_add_text(text.out, table);
    buffer_add_string(text.out, "[0]");
}

static void add_once(struct arena *arena, struct list *entries, const struct glue_entry *entry)
{
    const struct glue_entry *const *known = entries->items;
    for (size_t i = 0; i < entries->count; i++) {
        if (known[i] == entry) {
            return;
        }
    }
    *(const struct glue_entry **)list_add(arena, entries, sizeof entry) = entry;
}

static void add_uses(struct arena *arena, struct list *entries, const struct list *uses, size_t stride)
{
    const unsigned char *bytes = uses->items;
    for (size_t i = 0; i < uses->count; i++) {
        const struct glue_use *use = (const struct glue_use *)(const void *)(bytes + i * stride);
        if (use->entry != NULL) {
            add_once(arena, entries, use->entry);
        }
    }
}

void glue_used_entries(const struct glue_module *module, struct list *entries)
{
    struct arena *arena = module->work.arena;
    const struct glue_handler *handlers = module->handlers.items;
    const struct glue_selector *selectors = module->selectors.items;
    add_uses(arena, entries, &module->handlers, sizeof handlers[0]);
    for (size_t i = 0; i < module->handlers.count; i++) {
        add_uses(arena, entries, &handlers[i].emits, sizeof(struct glue_emit));
    }
    for (size_t i = 0; i < module->selectors.count; i++) {
        add_uses(arena, entries, &selectors[i].folds, sizeof(struct glue_use));
    }
}

static void add_use_once(struct arena *arena, struct list *uses, const struct glue_use *use)
{
    const struct glue_use *const *known = uses->items;
    for (size_t i = 0; i < uses->count; i++) {
        if (known[i]->entry == use->entry) {
            return;
        }
    }
    *(const struct glue_use **)list_add(arena, uses, sizeof use) = use;
}

void glue_emitted(const struct glue_module *module, struct list *uses, bool *open)
{
    const struct glue_handler *handlers = module->handlers.items;
    *open = false;
    for (size_t i = 0; i < module->handlers.count; i++) {
        const struct glue_emit *emits = handlers[i].emits.items;
        for (size_t j = 0; j < handlers[i].emits.count; j++) {
            *open = *open || emits[j].use.entry == NULL;
            if (emits[j].use.entry != NULL) {
                add_use_once(module->work.arena, uses, &emits[j].use);
            }
        }
    }
}
