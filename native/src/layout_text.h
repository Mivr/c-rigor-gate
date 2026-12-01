#ifndef RIGOR_LAYOUT_TEXT_H
#define RIGOR_LAYOUT_TEXT_H

#include "arena.h"
#include "failure.h"
#include "text.h"

struct text layout_escaped(struct arena *arena, struct text raw);
struct text layout_replaced(struct arena *arena, struct text raw);
struct text layout_lower(struct arena *arena, struct text value);
struct text layout_dirname(struct text path);
struct text layout_join(struct arena *arena, struct text directory, struct text name);
struct text layout_normpath(struct arena *arena, struct text path);
bool layout_os_path(struct arena *arena, struct text value, const char **path, struct failure *failure);
bool layout_read(struct arena *arena, struct text path, struct text *bytes, struct failure *failure);

#endif
