#ifndef RIGOR_ORACLE_H
#define RIGOR_ORACLE_H

#include "judge.h"
#include "pycheck.h"
#include "regex.h"
#include "text_set.h"

enum { ORACLE_PORT_COUNT = 8 };

extern const char *const oracle_ports[ORACLE_PORT_COUNT];

struct oracle_patterns {
    struct regex label;
    struct regex name;
    struct regex trace;
};

struct oracle_policy {
    bool required;
    struct text replayer;
    const struct json_value *traces;
    long long excluded_max;
};

struct oracle_round {
    struct text field;
    long long multiple;
};

struct oracle_table {
    struct json_value *idents;
    struct json_value *sha;
    struct text_set dropped;
    struct oracle_round *rounds;
    size_t round_count;
    bool dropped_ports[ORACLE_PORT_COUNT];
};

struct oracle_excluded {
    struct text_set traces;
    struct json_value *sha;
};

struct oracle_effect {
    struct text text;
    size_t port;
};

struct oracle_step {
    size_t line;
    struct text input;
    const struct oracle_effect *effects;
    size_t effect_count;
    struct text view;
    struct text state;
};

struct oracle_trace {
    struct text ident;
    struct text cfg;
    const struct oracle_step *steps;
    size_t step_count;
    size_t lines;
    struct text sha;
};

struct oracle_traces {
    struct oracle_trace *items;
    size_t count;
};

struct oracle_run {
    struct judge_context *context;
    struct oracle_patterns patterns;
    struct oracle_policy policy;
    bool has_bundle;
    struct text product;
    struct text bundle_sha;
    struct oracle_traces bundle;
    struct oracle_table table;
    struct oracle_excluded excluded;
    struct oracle_traces results;
};

struct oracle_source {
    struct text where;
    struct text data;
    bool allow_unsettled;
};

struct oracle_difference {
    size_t line;
    size_t byte;
};

struct oracle_run *oracle_start(struct judge_context *context);
bool oracle_digest(struct oracle_run *run, struct text *digest);
bool oracle_fail(struct judge_context *context, struct text where, struct text why);
const struct oracle_trace *oracle_find(const struct oracle_traces *traces, struct text ident);

bool oracle_load_policy(struct oracle_run *run, const char *path, size_t extra_frames);
bool oracle_load_table(struct oracle_run *run, const char *path, size_t extra_frames);
bool oracle_load_excluded(struct oracle_run *run, const char *path, size_t extra_frames);
bool oracle_load_bundle(struct oracle_run *run, const char *path, size_t extra_frames);
bool oracle_load_results(struct oracle_run *run, const char *directory);
bool oracle_parse_trace(struct judge_context *context, const struct oracle_source *source, struct oracle_trace *trace);

bool oracle_normalise(const struct oracle_table *table, struct pyaccess access, struct text text, struct text *normalised);
bool oracle_compare(struct oracle_run *run, const struct oracle_trace *rust, const struct oracle_trace *replay);

#endif
