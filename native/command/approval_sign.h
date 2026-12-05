#ifndef RIGOR_APPROVAL_SIGN_H
#define RIGOR_APPROVAL_SIGN_H

#include "signatures.h"

struct approval_request {
    struct text kind;
    struct text scope;
    struct text reason;
    struct text commit;
    const char *key;
    const char *directory;
};

bool approval_sign_create(struct signing signing, const struct approval_request *request, const char **path);
bool approval_sign_counter(struct signing signing, const char *json_path, const char *key, const char **path);

#endif
