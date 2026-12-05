#include "grade_command.h"

#include "cli.h"
#include "files.h"
#include "gate_files.h"
#include "grade_end.h"
#include "grade_run.h"
#include "grade_start.h"
#include "interrupts.h"
#include "look.h"
#include "signatures.h"
#include "standard_files.h"
#include "tree_daemon.h"
#include "verdict_grade.h"

#include <stdlib.h>
#include <string.h>

enum { GRADE_REPOSITORY, GRADE_BASE, GRADE_HEAD, GRADE_TASK, GRADE_PRODUCT, GRADE_APPROVALS, GRADE_WITNESS, GRADE_PERF, GRADE_ORACLE, GRADE_SIM_SALT };
enum { GRADE_ONLY = GRADE_SIM_SALT + 1, GRADE_SIGN_KEY, GRADE_WORK, GRADE_ALLOW_DIRTY, GRADE_TIER, GRADE_UNCACHED, GRADE_CELL, GRADE_OUT, GRADE_OPTIONS };
enum { TREE_COUNT = 2 };

static const char *const trees[TREE_COUNT] = {"tree", "tree-witness"};

static const struct option_spec grade_options[GRADE_OPTIONS] = {
    {"--product-repo", OPTION_VALUE, 1, true}, {"--base", OPTION_VALUE, 1, true},         {"--head", OPTION_VALUE, 1, true},
    {"--task", OPTION_VALUE, 1, true},         {"--product", OPTION_VALUE, 1, true},      {"--approvals", OPTION_VALUE, 1, false},
    {"--witness", OPTION_VALUE, 1, false},     {"--perf", OPTION_VALUE, 1, false},        {"--oracle", OPTION_VALUE, 1, false},
    {"--sim-salt", OPTION_VALUE, 1, false},    {"--only", OPTION_VALUE, 1, false},        {"--sign-key", OPTION_VALUE, 1, false},
    {"--work", OPTION_VALUE, 1, true},         {"--allow-dirty-gate", OPTION_FLAG, 0, false}, {"--tier", OPTION_VALUE, 1, false},
    {"--uncached", OPTION_FLAG, 0, false},     {"--product-cell", OPTION_VALUE, 1, false}, {"--out", OPTION_VALUE, 1, true}};

static const struct option_parser grade_parser = {"rigor grade",
                                                  "usage: rigor grade [-h] --product-repo PRODUCT_REPO --base BASE --head HEAD\n"
                                                  "                   --task TASK --product PRODUCT [--approvals APPROVALS]\n"
                                                  "                   [--witness DIR] [--perf DIR] [--oracle DIR]\n"
                                                  "                   [--sim-salt FILE] [--only A,B] [--sign-key SIGN_KEY] --work\n"
                                                  "                   WORK [--allow-dirty-gate] [--tier {merge,nightly}]\n"
                                                  "                   [--uncached] [--product-cell NAME] --out VERDICT_OUT\n",
                                                  grade_options, GRADE_OPTIONS};
static const struct option_choice tier_choice = {GRADE_TIER, verdict_tiers, VERDICT_TIER_COUNT};

struct path_option {
    size_t option;
    const char **path;
};

static bool read_paths(const struct command *command, struct grading *grading)
{
    const struct path_option paths[] = {{GRADE_REPOSITORY, &grading->options.repository}, {GRADE_TASK, &grading->sources.task},
                                        {GRADE_PRODUCT, &grading->sources.product},       {GRADE_APPROVALS, &grading->sources.approvals},
                                        {GRADE_WITNESS, &grading->options.witness},       {GRADE_PERF, &grading->options.perf},
                                        {GRADE_ORACLE, &grading->options.oracle},         {GRADE_SIM_SALT, &grading->sources.sim_salt},
                                        {GRADE_SIGN_KEY, &grading->options.sign_key},     {GRADE_WORK, &grading->work},
                                        {GRADE_OUT, &grading->options.verdict}};
    bool good = true;
    for (size_t i = 0; good && i < sizeof paths / sizeof paths[0]; i++) {
        const char *given = command_option(command, paths[i].option);
        good = given == NULL || files_absolute(grading->arena, given, paths[i].path, grading->failure);
    }
    return good;
}

static struct text text_option(const struct command *command, size_t option, const char *otherwise)
{
    return command_option(command, option) == NULL ? text_of(otherwise) : command_option_text(command, option);
}

static bool read_options(struct command *command, struct grading *grading)
{
    struct grade_options *options = &grading->options;
    const struct signing signing = {grading->arena, grading->failure};
    grading->command = command;
    grading->statuses = json_new(grading->arena, JSON_OBJECT);
    grading->left_to_judges = json_new(grading->arena, JSON_OBJECT);
    grading->archives = json_new(grading->arena, JSON_OBJECT);
    options->base = command_option(command, GRADE_BASE);
    options->head = command_option(command, GRADE_HEAD);
    options->only = command_option(command, GRADE_ONLY);
    options->tier = text_option(command, GRADE_TIER, "nightly");
    options->cell = text_option(command, GRADE_CELL, "");
    options->cell_given = command_option(command, GRADE_CELL) != NULL;
    options->uncached = options_has(&command->options, GRADE_UNCACHED);
    options->allow_dirty = options_has(&command->options, GRADE_ALLOW_DIRTY);
    grading->gate.built_from = getenv("RIGOR_GATE_COMMIT");
    return read_paths(command, grading) && gate_files_path(signing, "allowed_signers", &grading->sources.allowed_signers);
}

static bool write_verdict(const struct grading *grading, int *exit_code)
{
    const struct verdict_grade verdict = {
        .place = {grading->sources.order_file, grading_path(grading, "results"), grading->options.verdict},
        .facts = {grading->hashes, grading_path(grading, "tree"), grading->gate.commit, grading->product.name, grading->options.tier,
                  grading->gate.clean, grading->options.uncached},
        .order = grading->order,
        .check_classes = grading->check_classes,
        .head = grading->head,
        .approvals = grading->sources.approvals,
        .resolved = grading_path(grading, "approvals.resolved.json")};
    return verdict_grade_write(grading->command, &verdict, exit_code);
}

static bool refuse_stopped(const struct grade *grade)
{
    const struct failure *cause = &grade->problem.failure;
    return grading_refuse(grade->grading, "grading stopped by an internal error: ", cause->message);
}

static bool check_trees(const struct grade *grade, const size_t *left)
{
    bool good = true;
    for (size_t i = 0; good && i < TREE_COUNT; i++) {
        good = tree_daemon_require_stopped(grade->grading, trees[i], left[i]) && untouched_require(grade->grading, grade->files[i]);
    }
    return good;
}

static bool sign(const struct grading *grading)
{
    const struct signing signing = {grading->arena, grading->failure};
    struct buffer line;
    struct failure ignored;
    if (grading->options.sign_key == NULL) {
        return true;
    }
    if (!grading->gate.clean) {
        buffer_start(&line, grading->arena);
        buffer_add_string(&line, "rigor grade: dirty gate: the verdict is left unsigned");
        return command_print(grading->command, &line);
    }
    if (signatures_sign_verdict(signing, grading->options.sign_key, grading->options.verdict)) {
        return true;
    }
    failure_clear(&ignored);
    file_remove_if_present(grading->arena, grading->options.verdict, &ignored);
    return false;
}

static bool stop_daemons(const struct grading *grading, size_t *left)
{
    bool stopped = true;
    for (size_t i = 0; i < TREE_COUNT; i++) {
        stopped = tree_daemon_stop(grading, trees[i], &left[i]) && stopped;
    }
    return stopped;
}

static bool conclude(const struct grade *grade, const size_t *left, int *exit_code)
{
    if (grade->problem.gate != NULL) {
        return write_verdict(grade->grading, exit_code) && refuse_stopped(grade);
    }
    return check_trees(grade, left) && look_all_worked(grade->grading->arena, grade->grading->failure) &&
           write_verdict(grade->grading, exit_code) && sign(grade->grading);
}

static bool run_grade(struct command *command, int *exit_code)
{
    struct arena *arena = command_arena(command);
    struct grading *grading = arena_allocate(arena, sizeof *grading);
    struct grade *grade = arena_allocate(arena, sizeof *grade);
    size_t left[TREE_COUNT] = {0, 0};
    memset(grading, 0, sizeof *grading);
    memset(grade, 0, sizeof *grade);
    grading->arena = arena;
    grading->failure = command_failure(command);
    grade->grading = grading;
    interrupts_catch();
    if (!grade_end_adopt(grading) || !standard_files_open_missing(arena, grading->failure) || !read_options(command, grading) || !grade_start(grade)) {
        return grade_end_early(grading);
    }
    grade_run_prepare(grade);
    bool is_graded = grade_run_gates(grade);
    bool is_interrupted = interrupts_end() && grade->problem.gate == NULL;
    bool is_quiet = stop_daemons(grading, left);
    return grade_end_finish(grading) && is_graded && is_quiet &&
           (is_interrupted ? grading_refuse(grading, "interrupted", text_of("")) : conclude(grade, left, exit_code));
}

const struct command_entry grade_command = {"grade", NULL, &grade_parser, &tier_choice, run_grade};
