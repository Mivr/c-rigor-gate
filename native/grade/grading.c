#include "grading.h"

#include "directory.h"

const char *grading_path(const struct grading *grading, const char *name)
{
    return directory_join(grading->arena, grading->work, text_of(name));
}

const char *grading_beside_product(const struct grading *grading, const char *name)
{
    return directory_join(grading->arena, path_parent(grading->arena, grading->sources.product), text_of(name));
}

struct git grading_git(const struct grading *grading, const char *repository)
{
    return (struct git){grading->arena, grading->failure, repository};
}

bool grading_refuse(const struct grading *grading, const char *before, struct text detail)
{
    return failure_raise(grading->failure, "InternalError", buffer_wrapped(grading->arena, before, detail, ""));
}

enum gate_status grading_status(const struct grading *grading, const char *gate)
{
    const struct json_value *status = json_get_literal(grading->statuses, gate);
    return status == NULL ? GATE_NOT_RUN : (enum gate_status)status->integer;
}

bool grading_passed(const struct grading *grading, const char *gate)
{
    return grading_status(grading, gate) == GATE_PASS;
}

void grading_record(struct grading *grading, const char *gate, enum gate_status status)
{
    json_put_literal(grading->arena, grading->statuses, gate, json_integer(grading->arena, (long long)status));
}
