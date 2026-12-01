#ifndef RIGOR_APPROVAL_OPTIONS_H
#define RIGOR_APPROVAL_OPTIONS_H

#include "approvals.h"
#include "command.h"
#include "signatures.h"

struct approval_options {
    const char *approvals;
    const char *allowed_signers;
    const char *human_signers;
    const char *repository;
    const char *head;
};

bool approval_options_signers(struct signing signing, struct approval_options *options);
bool approval_options_load(struct command *command, struct approval_options options, struct approval_set *set);

#endif
