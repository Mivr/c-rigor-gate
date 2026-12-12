#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "ctest/ctest.h"

/* A function leaves bytes in its frame; the next call at the same depth reads its own uninitialised locals and must find
 * them. It finds them only when locals are not initialised (release zeroes them unless the test is `real_stack`) and the
 * frames are on the real stack: the areas escape to a helper, so under AddressSanitizer they are on its fake stack unless
 * the test is `real_stack`, and the fake stack gives the plant's smaller frame other memory than the probe's. */
enum { PLANT_BYTES = 64, AREA_BYTES = 256, NEEDLE = 0xa5 };

static void fill(volatile uint8_t *area, size_t length) {
    for (size_t index = 0; index < length; index++) {
        area[index] = NEEDLE;
    }
}

static size_t count(const volatile uint8_t *area, size_t length) {
    size_t found = 0;
    for (size_t index = 0; index < length; index++) {
        found += area[index] == NEEDLE ? 1 : 0;
    }
    return found;
}

static void (*volatile g_fill)(volatile uint8_t *area, size_t length) = fill;
static size_t (*volatile g_count)(const volatile uint8_t *area, size_t length) = count;

static void plant(void) {
    volatile uint8_t area[PLANT_BYTES];
    g_fill(area, PLANT_BYTES);
}

static size_t probe(void) {
    volatile uint8_t area[AREA_BYTES];
    return g_count(area, AREA_BYTES);
}

static void (*volatile g_plant)(void) = plant;
static size_t (*volatile g_probe)(void) = probe;

static void t_left_behind(ctest_t *t) {
    g_plant();
    CHECK(t, g_probe() >= PLANT_BYTES / 4);
}

CTEST_SUITE("probe", { "left_behind", t_left_behind })
