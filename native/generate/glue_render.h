#ifndef RIGOR_GLUE_RENDER_H
#define RIGOR_GLUE_RENDER_H

#include "glue_model.h"

struct glue_text {
    struct buffer *out;
    const struct glue_module *module;
};

void glue_add_prefix(struct glue_text text, const char *after);
void glue_add_kind(struct glue_text text, const struct glue_use *use);
void glue_add_count(struct glue_text text, const char *field, struct text table, const char *separator);
void glue_add_line(struct glue_text text, const char *first, struct text middle, const char *last);
void glue_used_entries(const struct glue_module *module, struct list *entries);
void glue_emitted(const struct glue_module *module, struct list *uses);
struct text glue_render_header(const struct glue_module *module);
struct text glue_render_source(const struct glue_module *module);
void glue_render_tables(struct glue_text text);
void glue_render_bounds(struct glue_text text);
void glue_render_open_emit(struct glue_text text, const struct glue_use *use);
void glue_render_counters(struct glue_text text);
void glue_render_resets(struct glue_text text, const struct glue_handler *handler);

#endif
