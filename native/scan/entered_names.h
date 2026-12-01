#ifndef RIGOR_SCAN_ENTERED_NAMES_H
#define RIGOR_SCAN_ENTERED_NAMES_H

#include "scanned_files.h"

struct entered_names {
    struct work work;
    struct names *names;
    struct id_map by_path;
    struct list headers;
};

const struct id_map *entered_names_of(struct entered_names *entered, struct scanned_file *file);

#endif
