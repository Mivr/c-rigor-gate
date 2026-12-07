#include "glue_render.h"

static void add_slot_kind(struct glue_text text, const struct glue_slot *slot, bool indexed)
{
    buffer_add_string(text.out, "ev_view_kind(view, ");
    if (!indexed) {
        buffer_add_unsigned(text.out, slot->position);
        buffer_add_string(text.out, ")");
        return;
    }
    buffer_add_string(text.out, "(uint16_t)(");
    buffer_add_unsigned(text.out, slot->position);
    buffer_add_string(text.out, "u + index))");
}

static void add_index_check(struct glue_text text, const struct glue_slot *slot, const char *refusal)
{
    buffer_add_string(text.out, "    if (index >= ");
    buffer_add_unsigned(text.out, slot->length);
    buffer_add_string(text.out, "u) return ");
    buffer_add_string(text.out, refusal);
    buffer_add_string(text.out, ";\n");
}

static void add_bound(struct glue_text text, const struct glue_slot *slot)
{
    bool indexed = slot->length > 0;
    buffer_add_string(text.out, "\nbool ");
    glue_add_prefix(text, "_");
    glue_add_line(text, "", slot->name, indexed ? "_bound(const ev_view *view, uint32_t index) {\n" : "_bound(const ev_view *view) {\n");
    if (indexed) {
        add_index_check(text, slot, "false");
    }
    buffer_add_string(text.out, "    return ");
    add_slot_kind(text, slot, indexed);
    buffer_add_string(text.out, " != EV_NO_KIND;\n}\n");
}

void glue_render_bounds(struct glue_text text)
{
    const struct glue_slot *slots = text.module->slots.items;
    for (size_t i = 0; i < text.module->slots.count; i++) {
        add_bound(text, &slots[i]);
    }
}

static long long handler_most(const struct glue_handler *handler, const struct glue_slot *slot)
{
    const struct glue_emit *emits = handler->emits.items;
    for (size_t i = 0; i < handler->emits.count; i++) {
        if (emits[i].use.entry == NULL && emits[i].use.slot == slot) {
            return emits[i].most;
        }
    }
    return 0;
}

static bool is_counted(const struct glue_module *module, const struct glue_slot *slot)
{
    const struct glue_handler *handlers = module->handlers.items;
    for (size_t i = 0; slot->length > 0 && i < module->handlers.count; i++) {
        if (handler_most(&handlers[i], slot) > 0) {
            return true;
        }
    }
    return false;
}

static void add_counter(struct glue_text text, const struct glue_slot *slot, const char *before, const char *after)
{
    buffer_add_string(text.out, before);
    glue_add_prefix(text, "_");
    glue_add_line(text, "", slot->name, "_left");
    buffer_add_string(text.out, after);
}

void glue_render_counters(struct glue_text text)
{
    const struct glue_slot *slots = text.module->slots.items;
    for (size_t i = 0; i < text.module->slots.count; i++) {
        if (is_counted(text.module, &slots[i])) {
            add_counter(text, &slots[i], "\nstatic uint32_t ", ";\n");
        }
    }
}

void glue_render_resets(struct glue_text text, const struct glue_handler *handler)
{
    const struct glue_slot *slots = text.module->slots.items;
    for (size_t i = 0; i < text.module->slots.count; i++) {
        if (is_counted(text.module, &slots[i])) {
            add_counter(text, &slots[i], "    ", " = ");
            buffer_add_signed(text.out, handler != NULL ? handler_most(handler, &slots[i]) : 0);
            buffer_add_string(text.out, "u;\n");
        }
    }
}

static void add_counted_reserve(struct glue_text text, const struct glue_slot *slot)
{
    add_counter(text, slot, "    if (", " == 0u) return NULL;\n    unsigned char *area = ev_reserve(out, ");
    add_slot_kind(text, slot, true);
    add_counter(text, slot, ", bytes);\n    if (area != NULL) ", "--;\n    return area;\n}\n");
}

void glue_render_open_emit(struct glue_text text, const struct glue_use *use)
{
    const struct glue_slot *slot = use->slot;
    buffer_add_string(text.out, "\nunsigned char *");
    if (slot->length > 0) {
        glue_add_prefix(text, "_");
        glue_add_line(text, "", slot->name, "_emit(ev_out *out, const ev_view *view, uint32_t index, uint32_t bytes) {\n");
        add_index_check(text, slot, "NULL");
        add_counted_reserve(text, slot);
        return;
    }
    glue_add_prefix(text, "_emit_");
    glue_add_line(text, "", slot->name, "(ev_out *out, const ev_view *view, uint32_t bytes) {\n");
    buffer_add_string(text.out, "    return ev_reserve(out, ");
    add_slot_kind(text, slot, false);
    buffer_add_string(text.out, ", bytes);\n}\n");
}
