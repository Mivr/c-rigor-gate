#include "lane_places.h"

#include "directory.h"
#include "files.h"
#include "gate_files.h"
#include "native_text.h"
#include "realpath.h"

#include <stdlib.h>

static bool resolve(const struct grading *grading, const char *path, const char **resolved)
{
    const char *absolute = NULL;
    struct text real;
    if (!files_absolute(grading->arena, path, &absolute, grading->failure) ||
        !python_realpath(grading->arena, text_of(absolute), &real, grading->failure)) {
        return false;
    }
    *resolved = arena_copy(grading->arena, real.bytes, real.length);
    return true;
}

static bool read_work(struct grading *grading, const char *given)
{
    const char *scratch = getenv("TMPDIR");
    if (given != NULL) {
        return files_absolute(grading->arena, given, &grading->work, grading->failure);
    }
    const char *lanes = directory_join(grading->arena, scratch == NULL ? "/var/tmp" : scratch, text_of("lane-mutants"));
    const char *work = directory_join(grading->arena, lanes, text_after_last(text_of(grading->options.repository), '/'));
    return files_absolute(grading->arena, work, &grading->work, grading->failure);
}

static bool is_below(struct text path, struct text directory)
{
    return text_starts_with(path, directory) &&
           (path.length == directory.length || text_is(directory, "/") || path.bytes[directory.length] == '/');
}

static bool require_apart(const struct grading *grading, const char *given)
{
    const char *work = NULL;
    const char *place = NULL;
    if (given == NULL) {
        return true;
    }
    if (!resolve(grading, grading->work, &work) || !resolve(grading, given, &place)) {
        return false;
    }
    return !is_below(text_of(place), text_of(work)) ||
           grading_refuse(grading, "the work directory is cleared, and it holds ", native_text_decode(grading->arena, place));
}

static bool check_work(const struct grading *grading, const struct lane_places *given)
{
    const char *const places[] = {grading->options.repository, given->product, given->approvals, given->allowed_signers};
    const char *work = NULL;
    for (size_t i = 0; i < sizeof places / sizeof places[0]; i++) {
        if (!require_apart(grading, places[i])) {
            return false;
        }
    }
    if (!resolve(grading, grading->work, &work)) {
        return false;
    }
    return !is_below(text_of(work), text_of(grading->options.repository)) ||
           grading_refuse(grading, "the work directory is cleared, and it is inside the checkout: ", native_text_decode(grading->arena, work));
}

static bool take_signers(struct grading *grading, const char *given)
{
    const struct signing signing = {grading->arena, grading->failure};
    grading->sources.allowed_signers = given;
    return (given != NULL || gate_files_path(signing, "allowed_signers", &grading->sources.allowed_signers)) &&
           gate_files_path(signing, "human_signers", &grading->sources.human_signers);
}

bool lane_places_read(struct grading *grading, const struct lane_places *given)
{
    struct verdict_sources *sources = &grading->sources;
    return resolve(grading, given->repository == NULL ? "." : given->repository, &grading->options.repository) &&
           files_absolute(grading->arena, given->product, &sources->product, grading->failure) &&
           (given->approvals == NULL || files_absolute(grading->arena, given->approvals, &sources->approvals, grading->failure)) &&
           take_signers(grading, given->allowed_signers) && read_work(grading, given->work) && check_work(grading, given);
}

bool lane_places_require_committed(const struct grading *grading)
{
    struct git git = grading_git(grading, grading->options.repository);
    struct text words[] = {text_of("status"), text_of("--porcelain=v1"), text_of("-z"), text_of("--untracked-files=no")};
    struct text changed;
    if (!git_output(&git, (struct git_words){words, sizeof words / sizeof words[0]}, &changed)) {
        return false;
    }
    struct text place = native_text_decode(grading->arena, grading->options.repository);
    return changed.length == 0 ||
           failure_raise(grading->failure, "InternalError",
                         buffer_wrapped(grading->arena, "", place, " has uncommitted changes to tracked files: commit them (the grade grades commits)"));
}
