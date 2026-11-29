/* The platform assumptions the gate's integer-width rule rests on (PORT-01, docs/structure.md). A product binary
 * includes this header in some source of its closure; if the target breaks one of them, the build stops here and
 * not three layers down in wrong arithmetic. Pure compile-time checks: no object, no code, no macro for the product. */
#ifndef RIGOR_RT_PLATFORM_H
#define RIGOR_RT_PLATFORM_H

#include <limits.h>
#include <stddef.h>
#include <stdint.h>

_Static_assert(CHAR_BIT == 8, "a byte is 8 bits");
_Static_assert((-1 & 3) == 3, "integers are two's complement");
_Static_assert(sizeof(size_t) == sizeof(void *), "size_t holds an object size and has the width of a pointer");
_Static_assert(sizeof(size_t) == 4 || sizeof(size_t) == 8, "size_t is 32 or 64 bits (wasm32 or LP64)");
_Static_assert(sizeof(int) >= 4, "int has at least 32 bits");
_Static_assert(sizeof(int32_t) == 4 && sizeof(int64_t) == 8, "fixed-width types have their width");
_Static_assert(SIZE_MAX >= UINT32_MAX, "size_t covers 32 bits");

#endif
