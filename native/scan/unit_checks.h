#ifndef RIGOR_SCAN_UNIT_CHECKS_H
#define RIGOR_SCAN_UNIT_CHECKS_H

#include "text_set.h"
#include "unit_files.h"

struct included_text {
    struct text source_path;
    struct list names;
};

struct list include_names(struct unit_files *files, struct text include_text);
bool check_source(struct unit_files *files, struct unit_file *file, struct text data);
bool check_read_files(struct unit_files *files, const struct text_set *paths);
bool check_declared_files(struct unit_files *files, const struct list *paths);
bool check_wrapper(struct unit_files *files, const struct included_text *included);

#endif
