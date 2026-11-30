#include "cat/catalog.h"
#include "ctest/ctest.h"
#include "i18n/i18n.h"

static void t_bg(ctest_t *t)
{
    CHECK_EQ_STR(t, i18n_text(&cv_catalog, 0, CV_CATALOG_HELLO), "\320\227\320\264\321\200\320\260\320\262\320\265\320\271");
    CHECK_EQ_STR(t, i18n_text(&cv_catalog, 0, CV_CATALOG_HELLO_BANG), "Zdrasti");
    CHECK_EQ_STR(t, i18n_text(&cv_catalog, 0, CV_CATALOG_LOCKER_0), "Shkafche {0}");
    CHECK_EQ_STR(t, i18n_text(&cv_catalog, 0, CV_CATALOG_OPEN_0_OF_1), "Otvoreno {1} ot {0}");
}

static void t_en(ctest_t *t)
{
    CHECK_EQ_STR(t, i18n_text(&cv_catalog, 1, CV_CATALOG_HELLO), "Hello");
    CHECK_EQ_STR(t, i18n_text(&cv_catalog, 1, CV_CATALOG_HELLO_BANG), "hello!");
    CHECK_EQ_STR(t, i18n_text(&cv_catalog, 1, CV_CATALOG_LOCKER_0), "Locker {0}");
    CHECK_EQ_STR(t, i18n_text(&cv_catalog, 1, CV_CATALOG_OPEN_0_OF_1), "Open {0} of {1}");
    CHECK_EQ_I64(t, CV_CATALOG__COUNT, 4);
}

CTEST_SUITE("catalog", { "bg", t_bg }, { "en", t_en })
