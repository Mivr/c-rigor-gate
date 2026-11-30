#include "ctest/ctest.h"
#include "parse/parse.h"

static void t_select(ctest_t *t) {
    const uint8_t first[5] = {'P', 'A', 0, 0, 0};
    const uint8_t second[6] = {'P', 'A', 0, 0, 1, 3};
    const uint8_t third[5] = {'P', 'A', 0, 0, 2};
    const uint8_t fourth[5] = {'P', 'A', 0, 0, 3};
    CHECK_EQ_I64(t, parse_run(first, 5), 1);
    CHECK_EQ_I64(t, parse_run(second, 6), 2);
    CHECK_EQ_I64(t, parse_run(third, 5), 3);
    CHECK_EQ_I64(t, parse_run(fourth, 5), 4);
}

static void t_reject(ctest_t *t) {
    const uint8_t record[5] = {'P', 'A', 0, 0, 1};
    const uint8_t magic[5] = {'X', 'A', 0, 0, 1};
    const uint8_t second[5] = {'P', 'X', 0, 0, 1};
    CHECK_EQ_I64(t, parse_run(record, 4), -1);
    CHECK_EQ_I64(t, parse_run(magic, 5), -1);
    CHECK_EQ_I64(t, parse_run(second, 5), -1);
}

CTEST_SUITE("parse", { "select", t_select }, { "reject", t_reject })
