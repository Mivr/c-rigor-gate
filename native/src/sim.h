#ifndef RIGOR_SIM_H
#define RIGOR_SIM_H

#include "facts.h"
#include "judge.h"
#include "pycheck.h"
#include "regex.h"
#include "regressions.h"
#include "text_set.h"

enum sim_tier { SIM_MERGE, SIM_NIGHTLY, SIM_TIER_COUNT };
enum sim_list { SIM_INVARIANTS, SIM_FAULTS, SIM_SCREENS, SIM_ZERO_COUNTERS, SIM_LIST_COUNT };
enum { SIM_SEED_DIGITS = 16, SIM_SHA_DIGITS = 64, SIM_SHA_BYTES = 32, SIM_SALT_BYTES = 64, SIM_SOAK_CHECK_COUNT = 3 };

extern const char *const sim_soak_checks[SIM_SOAK_CHECK_COUNT];

struct sim_words {
    const char *before;
    struct text name;
    const char *after;
};

struct sim_patterns {
    struct regex label;
    struct regex name;
    struct regex verdict;
};

struct sim_policy {
    bool required;
    struct text target;
    struct text_set profiles;
    long long seeds[SIM_TIER_COUNT];
    long long soak_days[SIM_TIER_COUNT];
    bool has_capacity;
    long long capacity_days;
};

struct sim_spec {
    struct text_set lists[SIM_LIST_COUNT];
    const struct json_value *faults;
    long long min_checked;
    long long min_fired;
    struct json_value *sha;
};

struct sim_salt {
    unsigned char bytes[SIM_SALT_BYTES];
    size_t length;
    struct text ident;
};

struct sim_row {
    struct text index;
    struct text seed;
    struct text trace;
    struct text state;
};

struct sim_rows {
    const struct sim_row *items;
    size_t count;
    const struct sim_row **sorted;
    struct text sha;
};

struct sim_result {
    struct text label;
    const struct json_value *stats;
    const struct json_value *failures;
    struct sim_rows rows;
    struct sim_rows release;
    const struct json_value *soak;
    struct text soak_sha;
};

struct sim_results {
    struct sim_result *items;
    size_t count;
};

struct sim_run {
    struct judge_context *context;
    struct sim_patterns patterns;
    struct json_value *document;
    struct sim_policy policy;
    struct text_set modules;
    struct sim_spec spec;
    struct sim_salt salt;
    struct facts_set facts;
    struct sim_results results;
    struct regressions regressions;
    const struct json_value *tier_value;
    enum sim_tier tier;
};

bool sim_fail(struct judge_context *context, struct sim_words where, struct sim_words why);
struct sim_words sim_word(const char *word);
struct sim_words sim_name(struct text name);
bool sim_only_keys(struct judge_context *context, struct sim_words where, const struct json_value *table, struct name_list names);
bool sim_integer(struct judge_context *context, struct sim_words where, const struct json_value *value, long long low);
bool sim_natural(struct judge_context *context, struct sim_words where, const struct json_value *value);
bool sim_is_hex(const struct json_value *value, size_t length);
bool sim_hex_digits(struct text value, size_t length);

bool sim_load_policy(struct sim_run *run, const char *path, size_t extra_frames);
bool sim_profile_modules(struct sim_run *run, const struct json_value *table);
bool sim_load_spec(struct sim_run *run, const char *path, size_t extra_frames);
bool sim_load_salt(struct sim_run *run, const char *path);
void sim_hex_bytes(struct text digits, unsigned char *bytes);
struct text sim_seed(struct arena *arena, const struct sim_salt *salt, const unsigned char *world, unsigned long long index);
long long sim_soak_required(const struct sim_run *run);

bool sim_load_results(struct sim_run *run, const char *directory);
bool sim_load_stats(struct sim_run *run, const char *path, const struct json_value **stats);
bool sim_failure_rows(struct sim_run *run, const char *path, const struct json_value *rows);
bool sim_has_keys(const struct json_value *object, struct name_list names);
bool sim_load_soak(struct sim_run *run, const char *path, struct sim_result *result);
bool sim_load_hashes(struct sim_run *run, const char *path, struct sim_rows *rows);
const struct sim_row *sim_row_find(const struct sim_rows *rows, struct text index);

bool sim_check_seeds(struct sim_run *run, const struct sim_result *result, const unsigned char *world);
bool sim_check_soak(struct sim_run *run, const struct sim_result *result, const unsigned char *world);
bool sim_seed_findings(struct sim_run *run, const struct sim_result *result);
void sim_mode_findings(struct sim_run *run, const struct sim_result *result);
bool sim_spec_findings(struct sim_run *run, const struct sim_result *result);
bool sim_soak_findings(struct sim_run *run, const struct sim_result *result);
bool sim_judge_results(struct sim_run *run);

#endif
