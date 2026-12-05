#include "approval_options.h"

#include "approval_document.h"
#include "approvals_verify.h"
#include "gate_files.h"
#include "git_run.h"

bool approval_options_signers(struct signing signing, struct approval_options *options)
{
    bool no_humans = options->human_signers == NULL || options->human_signers[0] == '\0';
    return (options->allowed_signers != NULL || gate_files_path(signing, "allowed_signers", &options->allowed_signers)) &&
           (!no_humans || gate_files_path(signing, "human_signers", &options->human_signers));
}

static struct json_value *verified(struct signing signing, const struct approval_options *options)
{
    struct git git = {signing.arena, signing.failure, options->repository};
    struct approval_sources sources = {.directory = options->approvals, .allowed_signers = options->allowed_signers,
                                       .human_signers = options->human_signers, .repository = options->repository};
    return git_resolve_commit(&git, options->head, &sources.head) ? approvals_verify(signing, &sources) : NULL;
}

bool approval_options_load(struct command *command, struct approval_options options, struct approval_set *set)
{
    struct signing signing = {command_arena(command), command_failure(command)};
    struct json_value *document = NULL;
    if (options.approvals == NULL) {
        struct json_value *none = json_new(signing.arena, JSON_ARRAY);
        document = approval_document_resolved(signing.arena, none, none);
        return approvals_take_resolved(&command->context, document, set);
    }
    if (options.repository == NULL || options.head == NULL) {
        return judge_internal_error(&command->context, text_of("--approvals needs --repo and --head"));
    }
    if (!approval_options_signers(signing, &options)) {
        return false;
    }
    document = verified(signing, &options);
    return document != NULL && approvals_take_resolved(&command->context, document, set);
}
