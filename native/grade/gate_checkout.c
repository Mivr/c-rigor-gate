#include "gate_checkout.h"

#include "directory.h"
#include "file_io.h"
#include "gate_files.h"
#include "git_run.h"

static const char *const taken_from_disk[] = {"order.txt", "check-classes.toml", "allowed_signers", "human_signers"};

static bool note_changed(struct grading *grading, const char *why, struct text what)
{
    grading->gate.clean = false;
    return grading->options.allow_dirty || grading_refuse(grading, why, what);
}

static bool check_program(const struct grading *grading)
{
    const char *built_from = grading->gate.built_from;
    return built_from == NULL || text_is(grading->gate.commit, built_from) ||
           grading_refuse(grading, "the gate got another commit while gate/rigor started, and this program is built from ", text_of(built_from));
}

static bool read_state(struct grading *grading)
{
    struct git git = grading_git(grading, grading->gate.root);
    struct text words[] = {text_of("status"), text_of("--porcelain=v1"), text_of("-z"), text_of("--untracked-files=no"),
                           text_of("--ignore-submodules=none")};
    struct text changed;
    if (!git_output(&git, (struct git_words){words, sizeof words / sizeof words[0]}, &changed)) {
        return false;
    }
    grading->gate.clean = true;
    if (changed.length > 0 && !note_changed(grading,
                                            "the gate checkout has uncommitted changes to tracked files (--allow-dirty-gate grades anyway, but the "
                                            "verdict can never verify)",
                                            text_of(""))) {
        return false;
    }
    return git_resolve_commit(&git, "HEAD", &grading->gate.commit) && check_program(grading);
}

static bool check_copy(struct grading *grading, const char *name, const char *copy)
{
    struct git git = grading_git(grading, grading->gate.root);
    struct text place = buffer_wrapped(grading->arena, "", grading->gate.commit, ":gate/");
    struct text words[] = {text_of("cat-file"), text_of("blob"), buffer_wrapped(grading->arena, place.bytes, text_of(name), "")};
    struct text committed;
    struct text copied;
    if (!git_output(&git, (struct git_words){words, sizeof words / sizeof words[0]}, &committed) ||
        !file_read(grading->arena, copy, &copied, grading->failure)) {
        return false;
    }
    return text_equal(committed, copied) || note_changed(grading, "the gate checkout has a change that git does not show: gate/", text_of(name));
}

bool gate_checkout_check_copies(struct grading *grading)
{
    const char *const copies[] = {grading->sources.order_file, grading->sources.check_classes, grading->sources.allowed_signers,
                                  grading->sources.human_signers};
    bool good = true;
    for (size_t i = 0; good && grading->gate.clean && i < sizeof copies / sizeof copies[0]; i++) {
        good = check_copy(grading, taken_from_disk[i], copies[i]);
    }
    return good;
}

bool gate_checkout_find(struct grading *grading)
{
    struct signing signing = {grading->arena, grading->failure};
    const char *order = NULL;
    if (!gate_files_path(signing, "order.txt", &order) || !gate_files_programs(signing, &grading->gate.programs)) {
        return false;
    }
    grading->sources.order_file = order;
    grading->sources.check_classes = directory_join(grading->arena, path_parent(grading->arena, order), text_of("check-classes.toml"));
    grading->gate.root = path_parent(grading->arena, path_parent(grading->arena, order));
    return read_state(grading);
}
