#include "lazy.h"

/* T143 fixtures of the two owner decisions of 2026-11-28 (selftest/mutate_schema/check.py, `check_lazy`, says what
 * each one must show). */

static unsigned long lazy_count;

/* Two mutants that do not compile, in the schema as standalone (the sealed -Werror): the second `|` made `&` reads
 * `a | b & c` ('&' within '|'), the second `||` made `&&` reads `a || b && c` ('&&' within '||'). The schema compile
 * finds both from the compiler's diagnostics; every other mutant of the source runs. The first `|` made `&`
 * (`a & b | c`) and the first `||` made `&&` do not compile standalone either, but in the schema they sit inside the
 * parentheses of the wrapper of the second one, so they compile and run: the test kills them, and with
 * `standalone = "unsettled"` they are killed where v1 says unviable. */
unsigned lazy_mask(unsigned a, unsigned b, unsigned c)
{
    return a | b | c;
}

int lazy_any(int a, int b, int c)
{
    return a || b || c;
}

/* `255u` made `256u` is always true for an unsigned char: unviable standalone. In the schema the literal is the arm
 * of a conditional, not a constant, so it compiles, runs and is killed. */
int lazy_below(unsigned char x)
{
    return x < 255u;
}

/* The standalone -O2 object passes, the schema run is stopped at the CPU limit. `i++` made `i--` counts from 0 down
 * to n through the wrap-around: 2^64 - n steps. At -O2 the optimiser computes the sum in closed form, so the standalone
 * mutant returns at once with a value the test does not tell apart (v1: survived). In the schema the step reads the
 * active mutant, so the loop is real and is stopped at the CPU limit, on a machine of any speed (killed-limit). */
unsigned long lazy_sum(unsigned long n)
{
    unsigned long s = 0u;
    for (unsigned long i = 0u; i != n; i++) {
        s += i;
    }
    return s;
}

/* A duplicate pair: deleting the first call or the second gives the same object. The test kills both. */
void lazy_bump(void)
{
    lazy_count += 1u;
}

void lazy_twice(void)
{
    lazy_bump();
    lazy_bump();
}

unsigned long lazy_counted(void)
{
    return lazy_count;
}
