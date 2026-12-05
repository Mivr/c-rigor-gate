#ifndef RIGOR_SCAN_OBJECT_SYMBOLS_H
#define RIGOR_SCAN_OBJECT_SYMBOLS_H

#include "json.h"
#include "text_set.h"
#include "work.h"

struct object_file {
    const char *program;
    const char *symbol_lister;
    const char *path;
};

struct object_symbols {
    struct text_set defined;
    struct text_set weak;
    struct text_set undefined;
    struct text_set mutable;
};

bool object_symbols_read(struct work work, const struct object_file *object, struct object_symbols *symbols);
bool object_mutable_read(struct work work, const struct object_file *object, struct object_symbols *symbols);
struct json_value *object_data_read(struct work work, const struct object_file *object);

#endif
