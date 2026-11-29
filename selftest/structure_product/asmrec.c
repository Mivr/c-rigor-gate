#include <stdint.h>
/* `hop` is only another name for loop_fn at link time. */
int32_t hop(int32_t n) __asm__("loop_fn");
int32_t loop_fn(int32_t n)
{
    return n <= 0 ? 0 : hop(n - 1);
}
