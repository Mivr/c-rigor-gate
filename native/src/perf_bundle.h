#ifndef RIGOR_PERF_BUNDLE_H
#define RIGOR_PERF_BUNDLE_H

#include "bundle_files.h"
#include "text_set.h"
#include "regex.h"
#include "toml_read.h"

struct perf_bundle_target {
    struct text ident;
    struct text module;
    struct text cost_class;
    struct text_set srcs;
    const struct json_value *sizes;
    const struct json_value *seed;
};

struct perf_bundle {
    struct text product;
    struct perf_bundle_target *targets;
    size_t count;
    struct bundle_files files;
    struct text manifest;
};

struct bundle_source {
    const char *directory;
    size_t extra_frames;
};

bool perf_bundle_load(struct judge_context *context, struct bundle_source source, struct perf_bundle *bundle);
bool bundle_parse_toml(struct judge_context *context, const char *name, struct toml_input input, struct json_value **document);
bool bundle_label_pattern(struct arena *arena, struct regex *label);

#endif
