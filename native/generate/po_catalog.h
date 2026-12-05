#ifndef RIGOR_PO_CATALOG_H
#define RIGOR_PO_CATALOG_H

#include "po_read.h"

struct po_language {
    struct text name;
    struct list files;
};

struct po_message {
    struct text msgid;
    size_t arguments;
    struct text *texts;
    struct text name;
};

struct po_name_override {
    struct text msgid;
    struct text words;
};

struct po_catalog {
    struct work work;
    struct text symbol;
    struct text source_language;
    struct list languages;
    struct list translations;
    struct list pots;
    struct list overrides;
    struct list messages;
    struct json_value *positions;
    size_t *translation_of;
};

bool po_catalog_is_source(const struct po_catalog *catalog, size_t language);
bool po_catalog_check_languages(const struct po_catalog *catalog);
bool po_catalog_build(struct po_catalog *catalog);
bool po_catalog_name_messages(struct po_catalog *catalog);

#endif
