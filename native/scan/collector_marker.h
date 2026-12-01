#ifndef RIGOR_SCAN_COLLECTOR_MARKER_H
#define RIGOR_SCAN_COLLECTOR_MARKER_H

#include "collector.h"
#include "directives.h"

bool collector_read_marker(struct collector *collector, const struct line_marker *marker);
struct text marker_file_name(struct arena *arena, const struct line_marker *marker);

#endif
