#ifndef RIGOR_SIGNATURES_H
#define RIGOR_SIGNATURES_H

#include "file_io.h"

struct signature_check {
    struct text data;
    const char *signature_path;
    const char *signers_path;
    const char *signature_namespace;
};

struct signing {
    struct arena *arena;
    struct failure *failure;
};

bool signatures_have_signer(struct signing signing, const struct signature_check *check, bool *valid);
bool signatures_made_by_listed_key(struct signing signing, const struct signature_check *check, bool *made);
bool signatures_sign_text(struct signing signing, const char *key, const struct signature_check *wanted, struct text *signature);
bool signatures_sign_approval(struct signing signing, const char *key, struct text data, struct text *signature);
bool signatures_sign_verdict(struct signing signing, const char *key, struct text written, const char *path);

extern const char signatures_approval_namespace[];
extern const char signatures_human_namespace[];
extern const char signatures_verdict_namespace[];

#endif
