#ifndef RIGOR_FILE_IO_H
#define RIGOR_FILE_IO_H

#include "failure.h"
#include "json.h"

int file_try_read(struct arena *arena, const char *path, struct text *contents);
bool file_read_descriptor(struct arena *arena, int descriptor, struct text *contents);
bool file_read(struct arena *arena, const char *path, struct text *contents, struct failure *failure);
bool file_write_all(int descriptor, struct text contents);
bool file_write_atomic(struct arena *arena, const char *path, struct text contents, struct failure *failure);
bool file_remove_if_present(struct arena *arena, const char *path, struct failure *failure);
bool file_is_regular(const char *path);
bool file_exceeds(const char *path, size_t limit);
bool file_current_directory(struct arena *arena, struct text *directory, struct failure *failure);
bool file_os_error(struct arena *arena, int error_number, const char *path, struct failure *failure);

#endif
