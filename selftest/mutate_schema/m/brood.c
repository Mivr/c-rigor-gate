#include "brood.h"

/* As hang.c: `left -= 1` -> `left += 1` (and `1` -> `0`) never ends. brood_test.c calls it in a process of another
 * session, so the limit has to be on the CPU time of the whole process tree and the kill has to reach it there. */
unsigned long brood_spin(unsigned long n)
{
    volatile unsigned long left = n;
    while (left != 0) {
        left -= 1;
    }
    return left;
}
