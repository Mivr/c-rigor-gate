#ifndef RIGOR_APPROVALS_VERIFY_H
#define RIGOR_APPROVALS_VERIFY_H

#include "json.h"
#include "signatures.h"

struct approval_sources {
    const char *directory;
    const char *allowed_signers;
    const char *human_signers;
    const char *repository;
    struct text head;
};

struct json_value *approvals_verify(struct signing signing, const struct approval_sources *sources);

#endif
