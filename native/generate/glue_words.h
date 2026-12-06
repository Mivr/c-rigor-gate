#ifndef RIGOR_GLUE_WORDS_H
#define RIGOR_GLUE_WORDS_H

#include "glue_model.h"

bool glue_refuse(const struct glue_module *module, const char *what, struct text name, const char *why);
bool glue_split(const struct glue_module *module, struct text spec, struct list *words);
bool glue_is_dotted(struct text name);
bool glue_is_word(struct text name);
struct text glue_entry_word(const struct glue_module *module, const struct glue_entry *entry);
struct text glue_use_word(const struct glue_module *module, const struct glue_use *use);
void glue_add_upper(struct buffer *out, struct text name);
bool glue_parse_count(struct text digits, long long *count);

#endif
