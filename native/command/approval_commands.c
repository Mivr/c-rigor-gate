#include "approval_commands.h"

#include "approval_options.h"
#include "approval_sign.h"
#include "approvals_resolve.h"
#include "cli.h"
#include "git_run.h"
#include "native_text.h"

enum { APPROVE_KIND, APPROVE_SCOPE, APPROVE_REASON, APPROVE_COMMIT, APPROVE_KEY, APPROVE_OUT, APPROVE_OPTIONS };
enum { COUNTERSIGN_APPROVAL, COUNTERSIGN_KEY, COUNTERSIGN_OPTIONS };
enum { RESOLVE_REPOSITORY, RESOLVE_HEAD, RESOLVE_APPROVALS, RESOLVE_ALLOWED, RESOLVE_HUMANS, RESOLVE_OUT, RESOLVE_OPTIONS };

static const struct option_spec approve_options[] = {
    {"--kind", OPTION_VALUE, 1, true},     {"--scope", OPTION_VALUE, 1, true}, {"--reason", OPTION_VALUE, 1, true},
    {"--repo-sha", OPTION_VALUE, 1, true}, {"--key", OPTION_VALUE, 1, true},   {"--out", OPTION_VALUE, 1, true}};
static const struct option_spec countersign_options[] = {{"--approval", OPTION_VALUE, 1, true}, {"--key", OPTION_VALUE, 1, true}};
static const struct option_spec resolve_options[] = {
    {"--repo", OPTION_VALUE, 1, true},             {"--head", OPTION_VALUE, 1, true},
    {"--approvals", OPTION_VALUE, 1, false},       {"--allowed-signers", OPTION_VALUE, 1, false},
    {"--human-signers", OPTION_VALUE, 1, false}, {"--out", OPTION_VALUE, 1, true}};

static const struct option_parser approve_parser = {"rigor approve",
                                                    "usage: rigor approve [-h] --kind KIND --scope SCOPE --reason REASON --repo-sha\n"
                                                    "                     REPO_SHA --key KEY --out OUT_DIR\n",
                                                    approve_options, APPROVE_OPTIONS};
static const struct option_parser countersign_parser = {
    "rigor countersign", "usage: rigor countersign [-h] --approval APPROVAL --key KEY\n", countersign_options, COUNTERSIGN_OPTIONS};
static const struct option_parser resolve_parser = {"rigor approvals resolve",
                                                    "usage: rigor approvals resolve [-h] --repo REPO --head HEAD\n"
                                                    "                               [--approvals APPROVALS]\n"
                                                    "                               [--allowed-signers ALLOWED_SIGNERS]\n"
                                                    "                               [--human-signers HUMAN_SIGNERS] --out\n"
                                                    "                               RESOLVED_OUT\n",
                                                    resolve_options, RESOLVE_OPTIONS};

static struct signing signing_of(const struct command *command)
{
    return (struct signing){command_arena(command), command_failure(command)};
}

static bool run_approve(struct command *command, int *exit_code)
{
    struct approval_request request = {.kind = command_option_text(command, APPROVE_KIND),
                                       .scope = command_option_text(command, APPROVE_SCOPE),
                                       .reason = command_option_text(command, APPROVE_REASON),
                                       .commit = command_option_text(command, APPROVE_COMMIT),
                                       .key = command_option(command, APPROVE_KEY),
                                       .directory = command_option(command, APPROVE_OUT)};
    const char *path = NULL;
    *exit_code = EXIT_PASS;
    return approval_sign_create(signing_of(command), &request, &path) && command_print_path(command, path);
}

static bool run_countersign(struct command *command, int *exit_code)
{
    const char *path = NULL;
    *exit_code = EXIT_PASS;
    return approval_sign_counter(signing_of(command), command_option(command, COUNTERSIGN_APPROVAL),
                                 command_option(command, COUNTERSIGN_KEY), &path) &&
           command_print_path(command, path);
}

static bool report_resolved(struct command *command, const struct json_value *document, const char *path)
{
    struct buffer line;
    command_message(command, &line);
    const struct json_value *error = json_get_literal(document, "error");
    if (error->kind != JSON_NULL) {
        buffer_add_text(&line, error->string);
        buffer_add_string(&line, " (written to ");
        buffer_add_text(&line, native_text_decode(command_arena(command), path));
        buffer_add_byte(&line, ')');
        return command_refuse(command, &line);
    }
    buffer_add_string(&line, "approvals: ");
    buffer_add_unsigned(&line, json_get_literal(document, "valid")->count);
    buffer_add_string(&line, " valid, ");
    buffer_add_unsigned(&line, json_get_literal(document, "problems")->count);
    buffer_add_string(&line, " problems");
    return command_print(command, &line);
}

static bool run_resolve(struct command *command, int *exit_code)
{
    struct signing signing = signing_of(command);
    struct git git = {signing.arena, signing.failure, command_option(command, RESOLVE_REPOSITORY)};
    struct approval_options options = {.allowed_signers = command_option(command, RESOLVE_ALLOWED),
                                       .human_signers = command_option(command, RESOLVE_HUMANS)};
    struct approval_sources sources = {.directory = command_option(command, RESOLVE_APPROVALS), .repository = git.repository};
    struct json_value *document = NULL;
    const char *out = command_option(command, RESOLVE_OUT);
    *exit_code = EXIT_PASS;
    if (!approval_options_signers(signing, &options)) {
        return false;
    }
    sources.allowed_signers = options.allowed_signers;
    sources.human_signers = options.human_signers;
    return git_resolve_commit(&git, command_option(command, RESOLVE_HEAD), &sources.head) &&
           approvals_resolve(signing, &sources, &document) && approvals_resolve_write(signing, out, document) &&
           report_resolved(command, document, out);
}

const struct command_entry approve_command = {"approve", NULL, &approve_parser, NULL, run_approve};
const struct command_entry countersign_command = {"countersign", NULL, &countersign_parser, NULL, run_countersign};
const struct command_entry approvals_resolve_command = {"approvals", "resolve", &resolve_parser, NULL, run_resolve};
