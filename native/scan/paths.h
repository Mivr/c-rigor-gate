#ifndef RIGOR_SCAN_PATHS_H
#define RIGOR_SCAN_PATHS_H

#include "work.h"

struct text path_absolute(struct arena *arena, struct text base, struct text path);
struct text path_join(struct arena *arena, struct text directory, struct text name);
struct text path_first_part(struct text path);
struct text path_display(struct arena *arena, struct text path);
bool path_is_under(struct text path, struct text directory);

#endif
