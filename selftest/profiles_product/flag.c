#include "flag.h"
int32_t flag_get(const int32_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
