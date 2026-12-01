#ifndef RIGOR_SCAN_GATE_HEADERS_H
#define RIGOR_SCAN_GATE_HEADERS_H

#include "id_map.h"
#include "names.h"

struct gate_header {
    unsigned guard;
    struct list paths;
    struct id_map names;
    struct id_map late_names;
};

struct gate_headers {
    struct list headers;
    struct id_map by_guard;
};

bool gate_headers_read(struct work work, struct names *names, const struct list *paths, struct gate_headers *headers);
const struct gate_header *gate_headers_find(const struct gate_headers *headers, unsigned guard);
bool gate_header_is_at(const struct gate_header *header, struct text normal_path);
bool reserved_prefixes_read(struct work work, const char *path, struct list *prefixes);

#endif
