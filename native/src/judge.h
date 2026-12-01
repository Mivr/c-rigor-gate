#ifndef RIGOR_JUDGE_H
#define RIGOR_JUDGE_H

#include "manifest.h"
#include "pyaccess.h"
#include "result.h"

struct judge_output {
    const char *name;
    struct text bytes;
};

enum { JUDGE_OUTPUT_CAPACITY = 4 };

struct judge_context {
    struct arena *arena;
    struct failure *failure;
    const struct manifest *manifest;
    struct gate_result *result;
    bool not_run;
    struct judge_output outputs[JUDGE_OUTPUT_CAPACITY];
    size_t output_count;
};

bool judge_path(struct judge_context *context, const char *role, const char **path);
bool judge_read_json(struct judge_context *context, const char *path, struct json_value **document);
bool judge_read_toml(struct judge_context *context, const char *path, size_t extra_frames, struct json_value **document);
bool judge_internal_error(struct judge_context *context, struct text message);
struct pyaccess judge_access(const struct judge_context *context);
void judge_add_output(struct judge_context *context, const char *name, struct text bytes);
struct json_value *judge_finding(struct judge_context *context, const char *rule, enum severity severity);
bool judge_error_value(struct judge_context *context, const char *before, const struct json_value *value);
bool judge_module_error(struct judge_context *context, struct text label, const char *why);
bool judge_error_joined(struct judge_context *context, const char *first, const char *second, struct text third);
struct json_value *judge_target_finding(struct judge_context *context, const char *rule, struct text target);

#endif
