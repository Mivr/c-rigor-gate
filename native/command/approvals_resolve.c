#include "approvals_resolve.h"

#include "approval_document.h"
#include "files.h"
#include "json_write.h"

#include <string.h>

bool approvals_resolve_write(struct signing signing, const char *path, const struct json_value *document)
{
    struct text bytes;
    return json_canonical_bytes(signing.arena, document, &bytes, signing.failure) &&
           file_write_atomic(signing.arena, path, bytes, signing.failure) &&
           files_make_read_only(signing.arena, path, signing.failure);
}

bool approvals_resolve(struct signing signing, const struct approval_sources *sources, struct json_value **document)
{
    struct failure problem;
    failure_clear(&problem);
    struct signing resolving = {signing.arena, &problem};
    *document = approvals_verify(resolving, sources);
    if (*document != NULL) {
        return true;
    }
    if (strcmp(problem.kind, "InternalError") != 0) {
        return failure_raise(signing.failure, problem.kind, problem.message);
    }
    *document = approval_document_error(signing.arena, problem.message);
    return true;
}
