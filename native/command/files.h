#ifndef RIGOR_FILES_H
#define RIGOR_FILES_H

#include "file_io.h"

#include <sys/types.h>

bool files_make_directory(struct arena *arena, const char *path, struct failure *failure);
bool files_make_directories(struct arena *arena, const char *path, bool may_exist, struct failure *failure);
bool files_create(struct arena *arena, const char *path, struct text contents, struct failure *failure);
bool files_make_read_only(struct arena *arena, const char *path, struct failure *failure);
bool files_absolute(struct arena *arena, const char *path, const char **absolute, struct failure *failure);
bool files_failed_as_bytes(struct arena *arena, const char *path, struct failure *failure);
bool files_look(struct arena *arena, const char *path, mode_t *type, struct failure *failure);
bool files_look_behind(struct arena *arena, const char *path, mode_t *type, struct failure *failure);
char *files_with_suffix(struct arena *arena, const char *path, const char *suffix);

#endif
