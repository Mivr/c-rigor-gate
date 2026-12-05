#include <stdlib.h>

#include "util.h"

int *util_make_zeros(size_t count);
int *util_make_zeros(size_t count) { return calloc(count, sizeof(int)); }
