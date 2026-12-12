#ifndef RIGOR_OUTPUT_FILE_H
#define RIGOR_OUTPUT_FILE_H

#include "failure.h"
#include "arena.h"

bool output_file_write(struct arena *arena, const char *path, struct text contents, struct failure *failure);
bool output_file_write_fresh(struct arena *arena, const char *path, struct text contents, struct failure *failure);
bool output_file_write_ascii(struct arena *arena, const char *path, struct text contents, struct failure *failure);

#endif
