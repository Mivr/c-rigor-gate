#include "clone_gate.h"

#include "approvals_resolve.h"
#include "base_locks.h"
#include "declared_cell.h"
#include "directory.h"
#include "history.h"
#include "layout_text.h"
#include "product_files.h"

enum { CLONE_TIMEOUT_SECONDS = 600 };

static const char *const clone_words[] = {"git",   "--literal-pathspecs",   "-c", "core.fsmonitor=false",
                                          "-c",    "core.hooksPath=/dev/null", "-c", "protocol.allow=never",
                                          "-c",    "protocol.file.allow=always", "clone", "--no-local",
                                          "--no-hardlinks", "--no-checkout", "--quiet", "--"};

enum { CLONE_WORDS = sizeof clone_words / sizeof clone_words[0] };

static bool clone_repository(const struct grading *grading)
{
    const char *from = grading->options.repository;
    struct text *words = arena_allocate(grading->arena, (CLONE_WORDS + 2) * sizeof *words);
    for (size_t i = 0; i < CLONE_WORDS; i++) {
        words[i] = text_of(clone_words[i]);
    }
    words[CLONE_WORDS] = text_of(from);
    words[CLONE_WORDS + 1] = text_of(grading_path(grading, "src"));
    struct child_call call = {words, CLONE_WORDS + 2, 0, git_environment, NULL, CLONE_TIMEOUT_SECONDS, NULL, 0};
    struct child_result result;
    if (!directory_exists(from)) {
        return grading_refuse(grading, "product repo is not a local directory: ", text_of(from));
    }
    return child_run_or_refuse(grading->arena, &call, &result, grading->failure) &&
           (result.code == 0 || grading_refuse(grading, "git clone failed: ", layout_replaced(grading->arena, result.errors)));
}

static bool resolve_approvals(const struct grading *grading)
{
    struct signing signing = {grading->arena, grading->failure};
    struct approval_sources sources = {grading->sources.approvals, grading->sources.allowed_signers, grading->sources.human_signers,
                                       grading_path(grading, "src"), grading->head};
    struct json_value *document = NULL;
    return approvals_resolve(signing, &sources, &document) &&
           approvals_resolve_write(signing, grading_path(grading, "approvals.resolved.json"), document);
}

static struct history_scope scope_of(const struct grading *grading, struct decoupling_config *config)
{
    bool frozen = product_files_decoupling(grading, config) && decoupling_freezes(config);
    return (struct history_scope){&grading->product, frozen ? config : NULL};
}

static bool read_history(const struct grading *grading, const struct git *git, struct text *merge_base)
{
    struct decoupling_config *config = arena_allocate(grading->arena, sizeof *config);
    struct history *history = arena_allocate(grading->arena, sizeof *history);
    struct git_range range = {.base = grading->base, .head = grading->head};
    if (!history_read(git, range, scope_of(grading, config), history)) {
        return false;
    }
    *merge_base = history->merge_base;
    return history_write(judge_access(&grading->command->context), grading_path(grading, "gitfacts"), history);
}

static bool check_out(const struct grading *grading, const struct git *git)
{
    struct text words[] = {text_of("checkout"), text_of("--quiet"), text_of("--detach"), text_of("--force"), grading->head};
    struct text nothing;
    return git_output(git, (struct git_words){words, sizeof words / sizeof words[0]}, &nothing);
}

bool clone_gate_take_head(struct grading *grading)
{
    struct git git = grading_git(grading, grading_path(grading, "src"));
    return clone_repository(grading) && git_resolve_commit(&git, grading->options.head, &grading->head) && declared_cell_choose(grading, &git) &&
           resolve_approvals(grading) && check_out(grading, &git);
}

bool clone_gate_run(struct grading *grading, struct gate_result *result)
{
    struct git git = grading_git(grading, grading_path(grading, "src"));
    struct text merge_base;
    result_start(grading->arena, result, text_of("clone"));
    if (!clone_repository(grading) || !git_resolve_commit(&git, grading->options.base, &grading->base) ||
        !git_resolve_commit(&git, grading->options.head, &grading->head) || !declared_cell_choose(grading, &git) ||
        !resolve_approvals(grading) ||
        !read_history(grading, &git, &merge_base) || !base_locks_write(grading, &git, merge_base) || !check_out(grading, &git)) {
        return false;
    }
    json_put_text(grading->arena, result->metadata, "base", grading->base);
    json_put_text(grading->arena, result->metadata, "head", grading->head);
    json_put_text(grading->arena, result->metadata, "merge_base", merge_base);
    return true;
}
