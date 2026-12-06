#ifndef RIGOR_FUZZ_H
#define RIGOR_FUZZ_H

#include "facts.h"
#include "judge.h"
#include "layering.h"
#include "regex.h"
#include "regressions.h"
#include "results_dir.h"
#include "text_set.h"

enum { FUZZ_DEFAULT_RUNS = 200000, FUZZ_MAX_RUNS = 2000000, FUZZ_FRAME_LIMIT = 300 };

struct fuzz_patterns {
    struct regex label;
    struct regex sha;
    struct regex verdict;
    struct regex frame;
    struct regex where;
    struct regex cell;
};

struct fuzz_module {
    struct text label;
    long long runs;
    bool has_exports;
    struct text_set exports;
};

struct fuzz_required {
    struct fuzz_module *items;
    size_t count;
};

struct fuzz_result {
    struct text label;
    bool passed;
    struct json_value *runs_done;
    struct json_value *corpus_files;
    struct text phase;
    struct text reproducer;
    struct text_set replayed;
    struct text top_frame;
    struct text frame_refused;
    struct text_list reached;
    bool tamper;
    bool timeout;
};

struct fuzz_results {
    struct fuzz_result *items;
    size_t count;
};

struct fuzz_run {
    struct judge_context *context;
    struct fuzz_patterns patterns;
    const struct json_value *table;
    struct text_set from_facts;
    struct fuzz_required required;
    struct facts_set facts;
    struct text cell;
    bool cell_is_root;
    struct fuzz_results results;
    struct regressions regressions;
    struct architecture architecture;
    bool has_architecture;
};

bool fuzz_fail(struct judge_context *context, struct text where, const char *why);
const char *fuzz_why(struct arena *arena, const char *before, struct text label, const char *after);
bool fuzz_load_policy(struct fuzz_run *run, const char *path, size_t extra_frames);
bool fuzz_load_regressions(struct fuzz_run *run, const char *path);
bool fuzz_load_results(struct fuzz_run *run, const char *directory);
bool fuzz_top_frame(struct fuzz_run *run, struct text report, struct fuzz_result *result);
bool fuzz_judge_results(struct fuzz_run *run);
const struct fuzz_module *fuzz_module_find(const struct fuzz_required *required, struct text label);
struct text fuzz_prefix(struct text value, size_t characters);
bool fuzz_reached_load(struct fuzz_run *run, const char *path, struct fuzz_result *result);
void fuzz_growth_findings(struct fuzz_run *run, const struct fuzz_result *result);

#endif
