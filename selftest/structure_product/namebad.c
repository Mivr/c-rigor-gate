#include <stdint.h>
/* A file-scope name the C library reserves (underscore and a capital): one reserved-identifier finding. */
static const int32_t _Count = 3;

int32_t name_bump(int32_t v);

int32_t name_bump(int32_t v)
{
    return v + _Count;
}
