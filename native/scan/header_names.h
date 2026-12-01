#ifndef RIGOR_SCAN_HEADER_NAMES_H
#define RIGOR_SCAN_HEADER_NAMES_H

#include "id_map.h"
#include "names.h"

bool header_names_of(struct work work, struct names *names, struct text source, struct id_map *found);
void header_names_in_lines(struct names *names, const struct list *lines, struct id_map *found);
void header_late_names_in_lines(struct names *names, const struct list *lines, struct id_map *found);

#endif
