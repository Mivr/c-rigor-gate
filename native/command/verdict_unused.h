#ifndef RIGOR_VERDICT_UNUSED_H
#define RIGOR_VERDICT_UNUSED_H

#include "approvals.h"
#include "verdict.h"

bool verdict_unused_approvals(struct judge_context *context, const struct approval_set *approvals, const struct gate_documents *documents,
                              struct json_value **unused);

#endif
