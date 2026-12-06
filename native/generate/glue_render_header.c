#include "glue_render.h"

#include "c_names.h"
#include "glue_words.h"

static void add_guard(struct glue_text text)
{
    struct text header = text.module->header;
    for (size_t i = 0; i < header.length; i++) {
        char byte = header.bytes[i];
        bool keep = c_name_is_alphanumeric(byte);
        buffer_add_byte(text.out, keep && byte >= 'a' && byte <= 'z' ? (char)(byte - 'a' + 'A') : keep ? byte : '_');
    }
}

static void add_includes(struct glue_text text)
{
    buffer_add_string(text.out, "\n#include <stdbool.h>\n#include <stdint.h>\n\n");
    for (size_t i = 0; i < text.module->includes.count; i++) {
        glue_add_line(text, "#include \"", list_text(&text.module->includes, i), "\"\n");
    }
}

static void add_slot_enum(struct glue_text text)
{
    const struct glue_slot *slots = text.module->slots.items;
    if (text.module->slots.count == 0) {
        return;
    }
    buffer_add_string(text.out, "\nenum {\n");
    for (size_t i = 0; i < text.module->slots.count; i++) {
        struct glue_use use = {.slot = &slots[i]};
        buffer_add_string(text.out, "    ");
        glue_add_kind(text, &use);
        buffer_add_string(text.out, " = EV_SCOPE_SLOT * EV_SCOPE_KINDS + ");
        buffer_add_unsigned(text.out, slots[i].position);
        buffer_add_string(text.out, i + 1 < text.module->slots.count ? ",\n" : "\n");
    }
    buffer_add_string(text.out, "};\n");
}

static void add_reads(struct glue_text text)
{
    const struct glue_read *reads = text.module->reads.items;
    for (size_t i = 0; i < text.module->reads.count; i++) {
        glue_add_line(text, "const ", reads[i].type, " *");
        glue_add_prefix(text, "_read_");
        glue_add_line(text, "", reads[i].word, "(const ev_view *view);\n");
    }
}

static void add_emit(struct glue_text text, const struct glue_use *use)
{
    if (use->entry == NULL && use->slot->length > 0) {
        buffer_add_string(text.out, "unsigned char *");
        glue_add_prefix(text, "_");
        glue_add_line(text, "", use->slot->name, "_emit(ev_out *out, const ev_view *view, uint32_t index, uint32_t bytes);\n");
        return;
    }
    if (use->entry == NULL) {
        buffer_add_string(text.out, "unsigned char *");
        glue_add_prefix(text, "_emit_");
        glue_add_line(text, "", use->slot->name, "(ev_out *out, const ev_view *view, uint32_t bytes);\n");
        return;
    }
    bool tail = use->entry->tail != GLUE_TAIL_NONE;
    buffer_add_string(text.out, tail ? "unsigned char *" : "bool ");
    glue_add_prefix(text, "_emit_");
    buffer_add_text(text.out, glue_entry_word(text.module, use->entry));
    glue_add_line(text, "(ev_out *out, const ", use->entry->layout, tail ? " *event, uint32_t tail_bytes);\n" : " *event);\n");
}

static void add_emits(struct glue_text text)
{
    struct list uses = {0};
    glue_emitted(text.module, &uses);
    for (size_t i = 0; i < uses.count; i++) {
        add_emit(text, ((const struct glue_use *const *)uses.items)[i]);
    }
}

static void add_bounds(struct glue_text text)
{
    const struct glue_slot *slots = text.module->slots.items;
    for (size_t i = 0; i < text.module->slots.count; i++) {
        buffer_add_string(text.out, "bool ");
        glue_add_prefix(text, "_");
        glue_add_line(text, "", slots[i].name, slots[i].length > 0 ? "_bound(const ev_view *view, uint32_t index);\n" : "_bound(const ev_view *view);\n");
    }
}

static void add_handlers(struct glue_text text)
{
    const struct glue_handler *handlers = text.module->handlers.items;
    for (size_t i = 0; i < text.module->handlers.count; i++) {
        buffer_add_string(text.out, "void ");
        glue_add_prefix(text, "_on_");
        buffer_add_text(text.out, glue_use_word(text.module, &handlers[i].use));
        glue_add_line(text, "(const ev_view *view, const ev_head *head, const ", handlers[i].use.entry->layout, " *event, ev_out *out);\n");
    }
}

static void add_folds(struct glue_text text, const struct glue_selector *selector)
{
    const struct glue_use *folds = selector->folds.items;
    for (size_t i = 0; i < selector->folds.count; i++) {
        buffer_add_string(text.out, "void ");
        glue_add_prefix(text, "_");
        glue_add_line(text, "", selector->member, "_on_");
        buffer_add_text(text.out, glue_use_word(text.module, &folds[i]));
        glue_add_line(text, "(", selector->type, " *state, const ev_head *head, const ");
        buffer_add_text(text.out, folds[i].entry->layout);
        buffer_add_string(text.out, folds[i].entry->tail != GLUE_TAIL_NONE ? " *event, ev_bytes tail);\n" : " *event);\n");
    }
}

static void add_body(struct glue_text text)
{
    const struct glue_selector *selectors = text.module->selectors.items;
    add_slot_enum(text);
    glue_add_line(text, "\nextern const ev_module ", text.module->prefix, "_module;\n\n");
    add_reads(text);
    add_bounds(text);
    add_emits(text);
    buffer_add_byte(text.out, '\n');
    add_handlers(text);
    for (size_t i = 0; i < text.module->selectors.count; i++) {
        add_folds(text, &selectors[i]);
    }
}

struct text glue_render_header(const struct glue_module *module)
{
    struct buffer out;
    buffer_start(&out, module->work.arena);
    struct glue_text text = {&out, module};
    buffer_add_string(&out, "#ifndef ");
    add_guard(text);
    buffer_add_string(&out, "\n#define ");
    add_guard(text);
    buffer_add_byte(&out, '\n');
    add_includes(text);
    add_body(text);
    buffer_add_string(&out, "\n#endif\n");
    return buffer_text(&out);
}
