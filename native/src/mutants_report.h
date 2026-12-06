#ifndef RIGOR_MUTANTS_REPORT_H
#define RIGOR_MUTANTS_REPORT_H

#include "judge.h"
#include "pycheck.h"
#include "regex.h"

struct object_digest {
    bool compiled;
    struct text hash;
};

struct mutant_source {
    struct text file;
    struct text *functions;
    size_t function_count;
    struct text *unmutated;
    size_t unmutated_count;
    const struct json_value *definitions;
    const struct json_value *skipped;
    const struct json_value *hidden;
    struct object_digest baseline;
    struct object_digest original;
    struct object_digest low;
};

struct mutant {
    const struct json_value *document;
    const struct json_value *runs;
    struct text ident;
    struct text file;
    struct text function;
    size_t source;
    struct object_digest object;
    bool has_low;
    struct object_digest low;
    const struct json_value *header;
    struct text header_base;
    struct text header_base_low;
};

struct mutant_report {
    struct text label;
    const struct json_value *tests;
    const struct json_value *baseline_runs;
    struct json_value *places;
    struct mutant_source *sources;
    size_t source_count;
    struct mutant *mutants;
    size_t mutant_count;
    const struct json_value *header_constants;
};

struct mutant_reports {
    struct mutant_report *items;
    size_t count;
};

struct report_patterns {
    struct regex label;
    struct regex hash;
    struct regex ident;
    struct regex test_name;
};

struct report_reader {
    struct judge_context *context;
    const char *path;
    const struct report_patterns *patterns;
    struct mutant_report *report;
};

struct report_part {
    const char *before;
    struct text ident;
    const char *after;
};

struct report_place {
    const char *directory;
    const char *refusal;
};

struct report_file {
    const char *path;
    struct json_value *document;
};

struct report_part mutants_report_part_of(const char *name);
bool mutants_report_fail(const struct report_reader *reader, struct report_part part, const char *why);
bool mutants_report_bad(const struct report_reader *reader, struct report_part part, const char *why, const struct json_value *value);
bool mutants_report_exact(const struct report_reader *reader, const struct json_value *value, struct name_list keys, struct report_part part);
bool mutants_report_text(const struct report_reader *reader, const struct json_value *value, struct report_part part, struct text *text);
bool mutants_report_field(const struct report_reader *reader, const struct json_value *entry, const char *key);
bool mutants_report_refuse(const struct report_reader *reader, const char *why);
bool mutants_report_refuse_value(const struct report_reader *reader, const char *why, const struct json_value *value);
bool mutants_report_integer(const struct report_reader *reader, const struct json_value *value, struct report_part part);
bool mutants_report_digest(const struct report_reader *reader, const struct json_value *info, struct report_part part, struct object_digest *digest);
bool mutants_report_run(const struct report_reader *reader, const struct json_value *run, struct report_part part);
bool mutants_report_sources(const struct report_reader *reader, const struct json_value *entries);
bool mutants_report_mutants(const struct report_reader *reader, const struct json_value *entries);
struct text mutant_baseline(const struct mutant_report *report, const struct mutant *mutant);
bool mutants_report_compile(struct arena *arena, struct report_patterns *patterns);
bool mutants_report_open(struct judge_context *context, const struct report_place *place, struct text name, struct report_file *file);
bool mutants_load_reports(struct judge_context *context, const char *directory, struct mutant_reports *reports);

#endif
