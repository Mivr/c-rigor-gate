#ifndef RIGOR_HUMAN_SIGNERS_H
#define RIGOR_HUMAN_SIGNERS_H

#include "signatures.h"

bool human_signers_check(struct signing signing, const char *path, const char *allowed_signers);

#endif
