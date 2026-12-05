#ifndef RIGOR_APPROVALS_RESOLVE_H
#define RIGOR_APPROVALS_RESOLVE_H

#include "approvals_verify.h"

bool approvals_resolve(struct signing signing, const struct approval_sources *sources, struct json_value **document);
bool approvals_resolve_write(struct signing signing, const char *path, const struct json_value *document);

#endif
