#ifndef RIGOR_GRADE_POLICY_H
#define RIGOR_GRADE_POLICY_H

#include "judge.h"
#include "text_set.h"
#include "toml_read.h"

struct grade_policy_source {
    const char *path;
    size_t extra_frames;
};

struct toml_wrap {
    const char *name;
    const char *what;
    bool decode_errors_only;
};

bool grade_policy_toml(struct judge_context *context, const struct toml_wrap *wrap, struct toml_input input,
                       struct json_value **document);
bool grade_policy_load(struct judge_context *context, struct grade_policy_source source, struct json_value **document);
bool grade_policy_module_tables(struct judge_context *context, const struct json_value *document, const struct json_value **tables);
bool grade_policy_labels(struct judge_context *context, const struct json_value *document, struct text_set *labels);

#endif
