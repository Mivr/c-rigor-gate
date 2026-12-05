#include "check_commands.h"

#include "approval_options.h"
#include "buckfiles.h"
#include "directory.h"
#include "gate_files.h"
#include "gate_report.h"
#include "history.h"
#include "native_text.h"
#include "structure_judge.h"
#include "suppressions_judge.h"
#include "third_party.h"

enum { ROOT, ALLOWED_LABELS, TEST_LABELS, BUCKFILES_OUT, BUCKFILES_OPTIONS };
enum { FACTS, POLICY, STRUCTURE_OUT, STRUCTURE_OPTIONS };
enum { REPOSITORY, BASE, HEAD, OUT, APPROVALS, ALLOWED, HUMANS, SUPPRESSIONS_OPTIONS };

static const struct option_spec buckfiles_options[] = {{"--root", OPTION_VALUE, 1, true},
                                                       {"--allowed-labels", OPTION_VALUE, 1, false},
                                                       {"--allowed-test-labels", OPTION_VALUE, 1, false},
                                                       {"--out", OPTION_VALUE, 1, false}};
static const struct option_spec structure_options[] = {{"--facts", OPTION_VALUE, 1, true},
                                                       {"--policy", OPTION_VALUE, 1, true},
                                                       {"--out", OPTION_VALUE, 1, false}};
static const struct option_spec suppressions_options[] = {{"--repo", OPTION_VALUE, 1, true},
                                                          {"--base", OPTION_VALUE, 1, true},
                                                          {"--head", OPTION_VALUE, 1, true},
                                                          {"--out", OPTION_VALUE, 1, false},
                                                          {"--approvals", OPTION_VALUE, 1, false},
                                                          {"--allowed-signers", OPTION_VALUE, 1, false},
                                                          {"--human-signers", OPTION_VALUE, 1, false}};

static const struct option_parser buckfiles_parser = {"rigor buckfiles",
                                                      "usage: rigor buckfiles [-h] --root ROOT [--allowed-labels ALLOWED_LABELS]\n"
                                                      "                       [--allowed-test-labels ALLOWED_TEST_LABELS] [--out OUT]\n",
                                                      buckfiles_options, BUCKFILES_OPTIONS};
static const struct option_parser structure_parser = {
    "rigor structure", "usage: rigor structure [-h] --facts FACTS --policy POLICY [--out OUT]\n", structure_options, STRUCTURE_OPTIONS};
static const struct option_parser suppressions_parser = {"rigor suppressions",
                                                         "usage: rigor suppressions [-h] --repo REPO --base BASE --head HEAD [--out OUT]\n"
                                                         "                          [--approvals APPROVALS]\n"
                                                         "                          [--allowed-signers ALLOWED_SIGNERS]\n"
                                                         "                          [--human-signers HUMAN_SIGNERS]\n",
                                                         suppressions_options, SUPPRESSIONS_OPTIONS};

static bool given_labels(struct command *command, size_t option, struct text_set *labels)
{
    const char *path = command_option(command, option);
    return path == NULL || third_party_labels(command_arena(command), path, labels, command_failure(command));
}

static bool default_labels(struct command *command, size_t option, struct text_set *labels)
{
    struct arena *arena = command_arena(command);
    const char *directory = NULL;
    if (command_option(command, option) != NULL) {
        return true;
    }
    const char *name = option == ALLOWED_LABELS ? "ALLOWED_LABELS" : "ALLOWED_TEST_LABELS";
    return gate_files_third_party((struct signing){arena, command_failure(command)}, &directory) &&
           third_party_labels(arena, directory_join(arena, directory, text_of(name)), labels, command_failure(command));
}

static bool check_root(struct command *command, const char *root)
{
    if (directory_exists(root)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, command_arena(command));
    buffer_add_string(&message, "not a directory: ");
    buffer_add_text(&message, native_text_decode(command_arena(command), root));
    return judge_internal_error(&command->context, buffer_text(&message));
}

static bool run_buckfiles(struct command *command, int *exit_code)
{
    struct text_set allowed;
    struct text_set test_allowed;
    struct buck_walk *walk = arena_allocate(command_arena(command), sizeof *walk);
    gate_report_start(command, "buckfiles", command_option(command, BUCKFILES_OUT));
    if (!check_root(command, command_option(command, ROOT)) || !given_labels(command, ALLOWED_LABELS, &allowed) ||
        !given_labels(command, TEST_LABELS, &test_allowed) || !default_labels(command, ALLOWED_LABELS, &allowed) ||
        !default_labels(command, TEST_LABELS, &test_allowed)) {
        return false;
    }
    buck_walk_start(walk, &command->context);
    walk->allowed = &allowed;
    walk->test_allowed = &test_allowed;
    return buck_walk_root(walk, command_option(command, ROOT)) && gate_report_finish(command, exit_code);
}

static bool run_structure(struct command *command, int *exit_code)
{
    struct structure_policy policy;
    gate_report_start(command, "structure", command_option(command, STRUCTURE_OUT));
    return structure_policy_read(&command->context, command_option(command, POLICY), &policy) &&
           structure_report(&command->context, command_option(command, FACTS), &policy) && gate_report_finish(command, exit_code);
}

static bool read_facts(struct command *command, struct history *history, struct gitfacts *facts)
{
    struct git git = {command_arena(command), command_failure(command), command_option(command, REPOSITORY)};
    struct git_range range;
    if (!git_resolve_commit(&git, command_option(command, HEAD), &range.head) ||
        !git_resolve_commit(&git, command_option(command, BASE), &range.base) || !history_read(&git, range, (struct history_scope){NULL, NULL}, history)) {
        return false;
    }
    facts->directory = NULL;
    facts->blobs = &history->blobs;
    facts->document = history_document(git.arena, history);
    return gitfacts_from_document(git.arena, facts, git.failure);
}

static bool run_suppressions(struct command *command, int *exit_code)
{
    struct history history;
    struct gitfacts facts;
    struct approval_set approvals;
    struct approval_options from = {command_option(command, APPROVALS), command_option(command, ALLOWED), command_option(command, HUMANS),
                                    command_option(command, REPOSITORY), command_option(command, HEAD)};
    gate_report_start(command, "suppressions", command_option(command, OUT));
    return read_facts(command, &history, &facts) && approval_options_load(command, from, &approvals) &&
           suppressions_decide(&command->context, &facts, &approvals, NULL) && gate_report_finish(command, exit_code);
}

const struct command_entry buckfiles_command = {"buckfiles", NULL, &buckfiles_parser, NULL, run_buckfiles};
const struct command_entry structure_command = {"structure", NULL, &structure_parser, NULL, run_structure};
const struct command_entry suppressions_command = {"suppressions", NULL, &suppressions_parser, NULL, run_suppressions};
