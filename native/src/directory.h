#ifndef RIGOR_DIRECTORY_H
#define RIGOR_DIRECTORY_H

#include "failure.h"
#include "text_set.h"

struct directory_listing {
    struct text *names;
    size_t count;
};

bool directory_exists(const char *path);
bool directory_list(struct arena *arena, const char *path, struct directory_listing *listing, struct failure *failure);
char *directory_join(struct arena *arena, const char *directory, struct text name);
bool path_is_link(const char *path);
bool path_lexists(const char *path);
char *path_parent(struct arena *arena, const char *path);

#endif
