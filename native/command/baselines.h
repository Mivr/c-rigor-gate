#ifndef RIGOR_BASELINES_H
#define RIGOR_BASELINES_H

#include "buffer.h"
#include "pyaccess.h"

struct baseline_key {
    struct text rule;
    struct text path;
    struct text symbol;
};

struct baseline_entry {
    struct baseline_key key;
    const struct json_value *measure;
    bool counted;
};

struct baseline {
    struct baseline_entry *items;
    size_t count;
};

struct baseline_source {
    struct text check;
    struct text bytes;
    struct text where;
};

extern const char baselines_directory[];
extern const char baselines_suffix[];
extern const char baselines_versions_suffix[];
extern const char baselines_approval_kind[];
extern const char baselines_rule[];
extern const char baselines_gate_status[];

bool baselines_is_check(struct text check);
bool baselines_require_check(struct pyaccess access, struct text check);
bool baselines_parse(struct pyaccess access, const struct baseline_source *source, struct baseline *baseline);
const struct baseline_entry *baselines_find(const struct baseline *baseline, const struct baseline_key *key);
bool baselines_finding_entry(struct pyaccess access, struct text check, const struct json_value *finding, struct baseline_entry *entry);
struct text baselines_key_text(struct arena *arena, const struct baseline_key *key);
bool baselines_is_sha256(struct text value);
struct text baselines_version_scope(struct arena *arena, struct text product, struct text check, struct text digest);

#endif
