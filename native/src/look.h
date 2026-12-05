#ifndef RIGOR_LOOK_H
#define RIGOR_LOOK_H

#include "arena.h"
#include "failure.h"

#include <stdbool.h>
#include <sys/stat.h>

bool look_means_absent(int error_number);
void look_note(const char *path, int error_number);
bool look_at(const char *path, struct stat *status);
bool look_behind(const char *path, struct stat *status);
bool look_all_worked(struct arena *arena, struct failure *failure);

#endif
