#ifndef RIGOR_SUPPRESSIONS_JUDGE_H
#define RIGOR_SUPPRESSIONS_JUDGE_H

#include "approvals.h"
#include "gitfacts.h"
#include "product_layout.h"

bool suppressions_judge(struct judge_context *context);
bool suppressions_decide(struct judge_context *context, const struct gitfacts *facts, const struct approval_set *approvals,
                         const struct product_config *product);

#endif
