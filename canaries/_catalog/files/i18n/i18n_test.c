#include "ctest/ctest.h"
#include "i18n/i18n.h"

static const char *const texts[8] = {"a0", "a1", "b0", "b1", "c0", "c1", "x0", "x1"};
static const uint8_t args[3] = {0, 1, 2};
static const i18n_catalog_t catalog = {3, 2, texts, args};

static void t_lookup(ctest_t *t)
{
    CHECK_EQ_STR(t, i18n_text(&catalog, 0, 0), "a0");
    CHECK_EQ_STR(t, i18n_text(&catalog, 1, 0), "a1");
    CHECK_EQ_STR(t, i18n_text(&catalog, 0, 1), "b0");
    CHECK_EQ_STR(t, i18n_text(&catalog, 1, 2), "c1");
}

static void t_bounds(ctest_t *t)
{
    CHECK(t, i18n_text(NULL, 0, 0) == NULL);
    CHECK(t, i18n_text(&catalog, 2, 0) == NULL);
    CHECK(t, i18n_text(&catalog, 0, 3) == NULL);
}

CTEST_SUITE("i18n", { "lookup", t_lookup }, { "bounds", t_bounds })
