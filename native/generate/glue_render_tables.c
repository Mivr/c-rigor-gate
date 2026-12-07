#include "glue_render.h"

#include "glue_words.h"

static struct text table_name(struct glue_text text, struct text middle, const char *suffix)
{
    struct buffer name;
    buffer_start(&name, text.module->work.arena);
    buffer_add_text(&name, text.module->prefix);
    buffer_add_string(&name, "_");
    buffer_add_text(&name, middle);
    buffer_add_string(&name, suffix);
    return buffer_text(&name);
}

static void add_entry_field(struct glue_text text, const struct glue_use *use)
{
    if (use->entry == NULL) {
        buffer_add_string(text.out, ".entry = NULL");
        return;
    }
    glue_add_line(text, ".entry = &", use->entry->object, "");
}

static void add_slots(struct glue_text text)
{
    const struct glue_slot *slots = text.module->slots.items;
    if (text.module->slots.count == 0) {
        return;
    }
    buffer_add_string(text.out, "\nstatic const ev_entry *const ");
    glue_add_prefix(text, "_slots[] = {");
    for (size_t i = 0; i < text.module->slots.count; i++) {
        buffer_add_string(text.out, i > 0 ? ", " : "");
        if (slots[i].entry != NULL) {
            glue_add_line(text, "&", slots[i].entry->object, "");
            continue;
        }
        for (size_t j = 0; j < (slots[i].length > 0 ? slots[i].length : 1); j++) {
            buffer_add_string(text.out, j > 0 ? ", NULL" : "NULL");
        }
    }
    buffer_add_string(text.out, "};\n");
}

static void add_emit_row(struct glue_text text, const struct glue_emit *emit, size_t position)
{
    buffer_add_string(text.out, "    {.kind = ");
    glue_add_kind(text, &emit->use);
    if (position > 0) {
        buffer_add_string(text.out, " + ");
        buffer_add_unsigned(text.out, position);
    }
    buffer_add_string(text.out, ", .most = ");
    buffer_add_signed(text.out, emit->most);
    buffer_add_string(text.out, ", ");
    add_entry_field(text, &emit->use);
    buffer_add_string(text.out, "},\n");
}

static void add_emit_table(struct glue_text text, const struct glue_handler *handler)
{
    const struct glue_emit *emits = handler->emits.items;
    struct text word = glue_use_word(text.module, &handler->use);
    glue_add_line(text, "\nstatic const ev_emit ", table_name(text, word, "_emits"), "[] = {\n");
    for (size_t i = 0; i < handler->emits.count; i++) {
        size_t length = emits[i].use.slot != NULL && emits[i].use.slot->length > 0 ? emits[i].use.slot->length : 1;
        for (size_t j = 0; j < length; j++) {
            add_emit_row(text, &emits[i], j);
        }
    }
    buffer_add_string(text.out, "};\n");
}

static void add_row_head(struct glue_text text, const struct glue_use *use)
{
    buffer_add_string(text.out, "    {.kind = ");
    glue_add_kind(text, use);
    glue_add_line(text, ", .least = sizeof(", use->entry->layout, "), ");
    add_entry_field(text, use);
}

static void add_handlers(struct glue_text text)
{
    const struct glue_handler *handlers = text.module->handlers.items;
    if (text.module->handlers.count == 0) {
        return;
    }
    glue_add_line(text, "\nstatic const ev_handler ", table_name(text, text_of("handlers"), ""), "[] = {\n");
    for (size_t i = 0; i < text.module->handlers.count; i++) {
        struct text word = glue_use_word(text.module, &handlers[i].use);
        add_row_head(text, &handlers[i].use);
        glue_add_line(text, ", .handle = ", table_name(text, text_of("thunk"), "_"), "");
        buffer_add_text(text.out, word);
        if (handlers[i].emits.count > 0) {
            buffer_add_string(text.out, ",\n     ");
            glue_add_count(text, "emit", table_name(text, word, "_emits"), ", ");
        }
        buffer_add_string(text.out, "},\n");
    }
    buffer_add_string(text.out, "};\n");
}

static void add_fold_table(struct glue_text text, const struct glue_selector *selector)
{
    const struct glue_use *folds = selector->folds.items;
    glue_add_line(text, "\nstatic const ev_fold ", table_name(text, selector->member, "_folds"), "[] = {\n");
    for (size_t i = 0; i < selector->folds.count; i++) {
        add_row_head(text, &folds[i]);
        glue_add_line(text, ", .fold = ", table_name(text, selector->member, "_thunk_"), "");
        buffer_add_text(text.out, glue_use_word(text.module, &folds[i]));
        buffer_add_string(text.out, "},\n");
    }
    buffer_add_string(text.out, "};\n");
}

static void add_selector_row(struct glue_text text, const struct glue_selector *selector)
{
    glue_add_line(text, "    {.name = \"", selector->name, "\", .offset = offsetof(");
    glue_add_line(text, "", text.module->state, ", ");
    glue_add_line(text, "", selector->member, "), .bytes = sizeof(");
    glue_add_line(text, "", selector->type, ")");
    if (selector->folds.count > 0) {
        buffer_add_string(text.out, ",\n     ");
        glue_add_count(text, "fold", table_name(text, selector->member, "_folds"), ", ");
    }
    buffer_add_string(text.out, "},\n");
}

static void add_selectors(struct glue_text text)
{
    const struct glue_selector *selectors = text.module->selectors.items;
    for (size_t i = 0; i < text.module->selectors.count; i++) {
        if (selectors[i].folds.count > 0) {
            add_fold_table(text, &selectors[i]);
        }
    }
    if (text.module->selectors.count == 0) {
        return;
    }
    glue_add_line(text, "\nstatic const ev_selector ", table_name(text, text_of("selectors"), ""), "[] = {\n");
    for (size_t i = 0; i < text.module->selectors.count; i++) {
        add_selector_row(text, &selectors[i]);
    }
    buffer_add_string(text.out, "};\n");
}

static void add_reads(struct glue_text text)
{
    const struct glue_read *reads = text.module->reads.items;
    if (text.module->reads.count == 0) {
        return;
    }
    glue_add_line(text, "\nstatic const ev_read ", table_name(text, text_of("reads"), ""), "[] = {\n");
    for (size_t i = 0; i < text.module->reads.count; i++) {
        glue_add_line(text, "    {.selector = \"", reads[i].selector, "\", .bytes = sizeof(");
        glue_add_line(text, "", reads[i].type, ")},\n");
    }
    buffer_add_string(text.out, "};\n");
}

static void add_descriptor_list(struct glue_text text, const char *field, size_t count)
{
    if (count == 0) {
        return;
    }
    struct buffer plural;
    buffer_start(&plural, text.module->work.arena);
    buffer_add_string(&plural, field);
    buffer_add_byte(&plural, 's');
    buffer_add_string(text.out, "    ");
    glue_add_count(text, field, table_name(text, buffer_text(&plural), ""), ",\n    ");
    buffer_add_string(text.out, ",\n");
}

static void add_descriptor(struct glue_text text)
{
    const struct glue_module *module = text.module;
    glue_add_line(text, "\nconst ev_module ", module->prefix, "_module = {\n");
    glue_add_line(text, "    .name = \"", module->name, "\",\n");
    add_descriptor_list(text, "handler", module->handlers.count);
    add_descriptor_list(text, "read", module->reads.count);
    add_descriptor_list(text, "selector", module->selectors.count);
    add_descriptor_list(text, "slot", module->slot_positions);
    if (module->state.length > 0) {
        glue_add_line(text, "    .state_bytes = sizeof(", module->state, "),\n");
    }
    if (module->scratch.length > 0) {
        glue_add_line(text, "    .scratch_bytes = sizeof(", module->scratch, "),\n");
    }
    buffer_add_string(text.out, "};\n");
}

void glue_render_tables(struct glue_text text)
{
    const struct glue_handler *handlers = text.module->handlers.items;
    add_slots(text);
    for (size_t i = 0; i < text.module->handlers.count; i++) {
        if (handlers[i].emits.count > 0) {
            add_emit_table(text, &handlers[i]);
        }
    }
    add_handlers(text);
    add_selectors(text);
    add_reads(text);
    add_descriptor(text);
}
