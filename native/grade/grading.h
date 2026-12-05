#ifndef RIGOR_GRADING_H
#define RIGOR_GRADING_H

#include "command.h"
#include "git_run.h"
#include "product_layout.h"
#include "text_set.h"
#include "verdict_snapshot.h"
#include "witness_bundle.h"

enum gate_status { GATE_NOT_RUN, GATE_PASS, GATE_FAIL };

struct grade_options {
    const char *repository;
    const char *base;
    const char *head;
    const char *witness;
    const char *oracle;
    const char *perf;
    const char *sign_key;
    const char *only;
    const char *verdict;
    struct text tier;
    struct text cell;
    bool cell_given;
    bool uncached;
    bool allow_dirty;
};

struct gate_checkout {
    const char *root;
    const char *programs;
    const char *built_from;
    struct text commit;
    bool clean;
};

struct grading {
    struct command *command;
    struct arena *arena;
    struct failure *failure;
    const char *work;
    struct grade_options options;
    struct gate_checkout gate;
    struct verdict_sources sources;
    struct json_value *hashes;
    struct text order;
    struct text check_classes;
    struct product_config product;
    struct text base;
    struct text head;
    struct json_value *statuses;
    struct json_value *left_to_judges;
    struct json_value *archives;
    struct text_set given;
    struct witness_bundle witness;
    bool is_test_author;
    bool marked;
    struct text cell_declared;
    struct text cell_refusal;
};

const char *grading_path(const struct grading *grading, const char *name);
const char *grading_beside_product(const struct grading *grading, const char *name);
struct git grading_git(const struct grading *grading, const char *repository);
bool grading_refuse(const struct grading *grading, const char *before, struct text detail);
bool grading_passed(const struct grading *grading, const char *gate);
enum gate_status grading_status(const struct grading *grading, const char *gate);
void grading_record(struct grading *grading, const char *gate, enum gate_status status);

#endif
