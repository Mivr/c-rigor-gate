#include <stdint.h>
#define DEFINE_GETTER(name, value) int32_t name(void) { return value; }

DEFINE_GETTER(macrofn, 7)
