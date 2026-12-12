#ifndef RIGOR_VERDICT_CHECK_H
#define RIGOR_VERDICT_CHECK_H

#include "json.h"
#include "signatures.h"

enum verdict_expectation {
    EXPECT_HEAD,
    EXPECT_GATE,
    EXPECT_POLICY,
    EXPECT_WITNESS,
    EXPECT_ORACLE,
    EXPECT_PERF,
    EXPECT_SIM_SALT,
    EXPECT_SIM_SPEC,
    EXPECT_BASELINES,
    EXPECT_WORKER_IMAGE,
    EXPECT_ARCHITECTURE,
    EXPECT_DECOUPLING,
    EXPECT_DECOUPLING_BASELINE,
    EXPECT_COUNT
};

struct verdict_request {
    struct text data;
    const char *signature;
    const char *allowed_signers;
    struct text expected[EXPECT_COUNT];
    struct text tier;
    bool require_uncached;
};

bool verdict_check(struct signing signing, const struct verdict_request *request, struct json_value *problems);

#endif
