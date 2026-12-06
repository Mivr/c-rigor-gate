#include <stdint.h>

#include "selftest/scratch_sanmodes/@PKG@/probe.h"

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

size_t probe_left_behind(void) {
    g_plant();
    return g_probe();
}
