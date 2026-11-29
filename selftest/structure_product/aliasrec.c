#include <stdint.h>
int32_t again(int32_t n) __attribute__((alias("real_loop")));
int32_t real_loop(int32_t n)
{
    return n <= 0 ? 0 : again(n - 1);
}
