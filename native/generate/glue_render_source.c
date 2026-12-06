#include "glue_render.h"

#include "glue_guards.h"
#include "glue_words.h"

static bool is_slotted(const struct glue_module *module, const struct glue_entry *entry)
{
    const struct glue_slot *slots = module->slots.items;
    for (size_t i = 0; i < module->slots.count; i++) {
        if (slots[i].entry == entry) {
            return true;
        }
    }
    return false;
}

static void add_kinds(struct glue_text text, const struct list *entries)
{
    const struct glue_entry *const *items = entries->items;
    bool any = false;
    for (size_t i = 0; i < entries->count; i++) {
        struct glue_use use = {.entry = items[i]};
        if (is_slotted(text.module, items[i])) {
            continue;
        }
        buffer_add_string(text.out, any ? ",\n    " : "\nenum {\n    ");
        glue_add_kind(text, &use);
        buffer_add_string(text.out, " = ");
        buffer_add_signed(text.out, items[i]->scope);
        buffer_add_string(text.out, " * EV_SCOPE_KINDS + ");
        buffer_add_signed(text.out, items[i]->index);
        any = true;
    }
    buffer_add_string(text.out, any ? "\n};\n" : "");
}

static void add_kind_asserts(struct glue_text text, const struct glue_entry *entry)
{
    buffer_add_string(text.out, "_Static_assert(");
    buffer_add_signed(text.out, entry->scope);
    glue_add_line(text, " != EV_SCOPE_SLOT, \"", entry->name, ": its scope is not that of the slots\");\n");
    buffer_add_string(text.out, "_Static_assert(");
    buffer_add_signed(text.out, entry->index);
    glue_add_line(text, " < EV_SCOPE_KINDS, \"", entry->name, ": its index is within its scope\");\n");
    buffer_add_string(text.out, "_Static_assert(");
    buffer_add_signed(text.out, entry->scope);
    buffer_add_string(text.out, " * EV_SCOPE_KINDS + ");
    buffer_add_signed(text.out, entry->index);
    glue_add_line(text, " < EV_NO_KIND, \"", entry->name, ": its kind is below EV_NO_KIND\");\n");
}

static void add_slot_asserts(struct glue_text text)
{
    size_t count = text.module->slots.count;
    if (count == 0) {
        return;
    }
    buffer_add_string(text.out, "_Static_assert(EV_SCOPE_SLOT * EV_SCOPE_KINDS + ");
    buffer_add_unsigned(text.out, count - 1);
    buffer_add_string(text.out, " < EV_NO_KIND && ");
    buffer_add_unsigned(text.out, count);
    buffer_add_string(text.out, " <= EV_SCOPE_KINDS, \"the slots have kinds of their own\");\n");
}

static void add_asserts(struct glue_text text, const struct list *entries)
{
    const struct glue_entry *const *items = entries->items;
    buffer_add_byte(text.out, '\n');
    for (size_t i = 0; i < entries->count; i++) {
        glue_add_line(text, "_Static_assert(sizeof(", items[i]->layout, ") == ");
        buffer_add_signed(text.out, items[i]->fixed_bytes);
        glue_add_line(text, ", \"", items[i]->name, ": the fixed part is ");
        buffer_add_signed(text.out, items[i]->fixed_bytes);
        buffer_add_string(text.out, " bytes\");\n");
        if (!is_slotted(text.module, items[i])) {
            add_kind_asserts(text, items[i]);
        }
    }
    add_slot_asserts(text);
}

static void add_copy(struct glue_text text, const struct glue_entry *entry)
{
    glue_add_line(text, "    ", entry->layout, " event;\n    memcpy(&event, payload, sizeof event);\n");
}

static void add_handler_thunks(struct glue_text text)
{
    const struct glue_handler *handlers = text.module->handlers.items;
    for (size_t i = 0; i < text.module->handlers.count; i++) {
        struct text word = glue_use_word(text.module, &handlers[i].use);
        buffer_add_string(text.out, "\nstatic void ");
        glue_add_prefix(text, "_thunk_");
        glue_add_line(text, "", word, "(const ev_view *view, const ev_head *head, const unsigned char *payload, ev_out *out) {\n");
        add_copy(text, handlers[i].use.entry);
        buffer_add_string(text.out, "    ");
        glue_add_prefix(text, "_on_");
        glue_add_line(text, "", word, "(view, head, &event, out);\n}\n");
    }
}

static void add_fold_thunk(struct glue_text text, const struct glue_selector *selector, const struct glue_use *fold)
{
    struct text word = glue_use_word(text.module, fold);
    bool tail = fold->entry->tail != GLUE_TAIL_NONE;
    buffer_add_string(text.out, "\nstatic void ");
    glue_add_prefix(text, "_");
    glue_add_line(text, "", selector->member, "_thunk_");
    glue_add_line(text, "", word, "(void *state, const ev_head *head, const unsigned char *payload) {\n");
    add_copy(text, fold->entry);
    if (tail) {
        buffer_add_string(text.out, "    uint32_t fixed = sizeof event;\n");
        buffer_add_string(text.out, "    ev_bytes tail = {.bytes = payload + fixed, .len = head->len - fixed};\n");
    }
    buffer_add_string(text.out, "    ");
    glue_add_prefix(text, "_");
    glue_add_line(text, "", selector->member, "_on_");
    glue_add_line(text, "", word, tail ? "(state, head, &event, tail);\n}\n" : "(state, head, &event);\n}\n");
}

static void add_fold_thunks(struct glue_text text)
{
    const struct glue_selector *selectors = text.module->selectors.items;
    for (size_t i = 0; i < text.module->selectors.count; i++) {
        const struct glue_use *folds = selectors[i].folds.items;
        for (size_t j = 0; j < selectors[i].folds.count; j++) {
            add_fold_thunk(text, &selectors[i], &folds[j]);
        }
    }
}

static void add_accessors(struct glue_text text)
{
    const struct glue_read *reads = text.module->reads.items;
    for (size_t i = 0; i < text.module->reads.count; i++) {
        glue_add_line(text, "\nconst ", reads[i].type, " *");
        glue_add_prefix(text, "_read_");
        glue_add_line(text, "", reads[i].word, "(const ev_view *view) {\n    return ev_view_state(view, ");
        buffer_add_unsigned(text.out, i);
        glue_add_line(text, ", sizeof(", reads[i].type, "));\n}\n");
    }
}

static void add_emit_head(struct glue_text text, const struct glue_use *use, bool tail)
{
    buffer_add_string(text.out, tail ? "\nunsigned char *" : "\nbool ");
    glue_add_prefix(text, "_emit_");
    buffer_add_text(text.out, glue_entry_word(text.module, use->entry));
    glue_add_line(text, "(ev_out *out, const ", use->entry->layout, tail ? " *event, uint32_t tail_bytes) {\n" : " *event) {\n");
    buffer_add_string(text.out, "    unsigned char *payload = ev_reserve(out, ");
    glue_add_kind(text, use);
}

static void add_emit(struct glue_text text, const struct glue_use *use)
{
    bool tail = use->entry->tail != GLUE_TAIL_NONE;
    add_emit_head(text, use, tail);
    if (!tail) {
        buffer_add_string(text.out, ", sizeof *event);\n    if (payload == NULL) return false;\n    memcpy(payload, event, sizeof *event);\n");
        buffer_add_string(text.out, "    ev_commit(out);\n    return true;\n}\n");
        return;
    }
    buffer_add_string(text.out, ", tail_bytes > UINT32_MAX - ");
    buffer_add_signed(text.out, use->entry->fixed_bytes);
    buffer_add_string(text.out, "u ? UINT32_MAX : ");
    buffer_add_signed(text.out, use->entry->fixed_bytes);
    buffer_add_string(text.out, "u + tail_bytes);\n    if (payload == NULL) return NULL;\n    memcpy(payload, event, sizeof *event);\n");
    buffer_add_string(text.out, "    return payload + sizeof *event;\n}\n");
}

static void add_open_emit(struct glue_text text, const struct glue_use *use)
{
    buffer_add_string(text.out, "\nunsigned char *");
    glue_add_prefix(text, "_emit_");
    glue_add_line(text, "", use->slot->name, "(ev_out *out, const ev_view *view, uint32_t bytes) {\n");
    buffer_add_string(text.out, "    return ev_reserve(out, ev_view_kind(view, ");
    buffer_add_unsigned(text.out, use->slot_index);
    buffer_add_string(text.out, "), bytes);\n}\n");
}

static void add_emits(struct glue_text text)
{
    struct list uses = {0};
    glue_emitted(text.module, &uses);
    for (size_t i = 0; i < uses.count; i++) {
        const struct glue_use *use = ((const struct glue_use *const *)uses.items)[i];
        if (use->entry == NULL) {
            add_open_emit(text, use);
            continue;
        }
        add_emit(text, use);
    }
}

static struct text render_body(const struct glue_module *module)
{
    struct buffer out;
    struct list entries = {0};
    buffer_start(&out, module->work.arena);
    struct glue_text text = {&out, module};
    glue_used_entries(module, &entries);
    add_kinds(text, &entries);
    add_asserts(text, &entries);
    add_handler_thunks(text);
    add_fold_thunks(text);
    glue_render_tables(text);
    add_accessors(text);
    add_emits(text);
    return buffer_text(&out);
}

struct text glue_render_source(const struct glue_module *module)
{
    struct buffer out;
    buffer_start(&out, module->work.arena);
    struct text body = render_body(module);
    buffer_add_string(&out, "#include <stddef.h>\n#include <stdint.h>\n#include <string.h>\n\n");
    glue_add_line((struct glue_text){&out, module}, "#include \"", module->header, "\"\n");
    glue_add_guards(&out, glue_render_header(module), body);
    buffer_add_text(&out, body);
    return buffer_text(&out);
}
