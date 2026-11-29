#include <stdint.h>
/* Two external functions that differ only in case: two identifier-collision findings. */
int32_t pick_tag(int32_t v);
int32_t Pick_tag(int32_t v);

int32_t pick_tag(int32_t v)
{
    return v + 1;
}

int32_t Pick_tag(int32_t v)
{
    return v + 2;
}
