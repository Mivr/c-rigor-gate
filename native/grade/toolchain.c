#include "toolchain.h"

#include "event_log.h"
#include "file_io.h"
#include "layout_text.h"
#include "pytext.h"
#include "regex.h"
#include "sha256.h"
#include "tree_daemon.h"

enum { STDERR_TAIL = 3000, STEP_WORDS = 8 };

static const char *const trees[] = {"llvm", "sysroot", "ndk", "android_build_tools", "android_platform", "jdk"};

enum { TREE_COUNT = sizeof trees / sizeof trees[0] };

struct step {
    const struct grading *grading;
    const char *tree;
    const char *name;
    const char *suffix;
    int code;
    struct text errors;
    struct event_summary events;
};

struct mismatch {
    const char *step;
    int code;
    struct text errors;
    const char *tree;
    const struct verification *verification;
};

static const char *log_path(const struct step *step)
{
    struct text name = buffer_wrapped(step->grading->arena, "commands/toolchain-", text_of(step->name), ".json-lines");
    return grading_path(step->grading, name.bytes);
}

static bool call_step(struct step *step, const char *log)
{
    struct arena *arena = step->grading->arena;
    const char *const fixed[] = {"build", "--target-platforms", "toolchains//:linux_release", "--materializations", "none", "--event-log", log};
    struct text words[STEP_WORDS + TREE_COUNT];
    struct buck_call buck = {step->tree, words, 0};
    struct child_result result;
    for (size_t i = 0; i < sizeof fixed / sizeof fixed[0]; i++) {
        words[buck.count++] = text_of(fixed[i]);
    }
    if (text_is(text_of(step->name), "verify")) {
        words[buck.count++] = text_of("--no-remote-cache");
    }
    for (size_t i = 0; i < TREE_COUNT; i++) {
        words[buck.count++] = buffer_wrapped(arena, "toolchains//:", text_of(trees[i]), step->suffix);
    }
    if (!tree_buck_run(step->grading, &buck, &result)) {
        return false;
    }
    step->code = result.code;
    step->errors = result.errors;
    return true;
}

static bool run_step(struct step *step)
{
    const struct grading *grading = step->grading;
    const struct event_log log = {log_path(step), EVENT_BUILD};
    if (!file_remove_if_present(grading->arena, log.path, grading->failure) || !call_step(step, log.path) ||
        !event_log_read(grading->arena, &log, &step->events, grading->failure)) {
        return false;
    }
    return step->events.farm_failure.length == 0 ||
           grading_refuse(grading, "the farm failed while the toolchain was verified: ", step->events.farm_failure);
}

static const struct verification *verification_of(const struct step *step, struct text target)
{
    const struct verification *found = NULL;
    size_t count = 0;
    for (size_t i = 0; i < step->events.verification_count; i++) {
        if (text_equal(step->events.verifications[i].target, target)) {
            found = &step->events.verifications[i];
            count++;
        }
    }
    return count == 1 ? found : NULL;
}

static const char *tree_of(const struct step *step, struct text target)
{
    for (size_t i = 0; i < TREE_COUNT; i++) {
        if (text_is(target, trees[i]) || text_equal(target, buffer_wrapped(step->grading->arena, "", text_of(trees[i]), step->suffix))) {
            return trees[i];
        }
    }
    return NULL;
}

static struct json_value *first_difference(struct arena *arena, const struct verification *verification)
{
    static const char *const kinds[] = {"missing", "extra", "changed"};
    struct text path;
    for (size_t i = 0; verification != NULL && i < sizeof kinds / sizeof kinds[0]; i++) {
        struct buffer pattern;
        struct regex difference;
        struct regex_found found = {.start = 0};
        buffer_start(&pattern, arena);
        buffer_add_string(&pattern, "(?:^|\\n)");
        buffer_add_string(&pattern, kinds[i]);
        buffer_add_string(&pattern, ": (?P<path>[^\\n]+)");
        if (regex_compile(arena, buffer_text(&pattern).bytes, &difference) && regex_search(arena, &difference, verification->errors, &found) &&
            regex_group(&difference, &found, "path", &path)) {
            return json_string(arena, path);
        }
    }
    return json_new(arena, JSON_NULL);
}

static void keep_first_failure(const struct step *step, struct mismatch *mismatch)
{
    for (size_t i = 0; mismatch->tree == NULL && i < step->events.verification_count; i++) {
        const struct verification *verification = &step->events.verifications[i];
        bool has_compared = text_is(text_of(step->name), "verify") || first_difference(step->grading->arena, verification)->kind == JSON_STRING;
        if (verification->has_failed && has_compared) {
            mismatch->step = "verify";
            mismatch->verification = verification;
            mismatch->tree = tree_of(step, verification->target);
        }
    }
}

static bool check_verifications(const struct step *step, struct mismatch *mismatch)
{
    struct arena *arena = step->grading->arena;
    for (size_t i = 0; i < TREE_COUNT; i++) {
        const struct verification *verification = verification_of(step, buffer_wrapped(arena, "", text_of(trees[i]), step->suffix));
        if (verification == NULL || verification->has_failed) {
            return grading_refuse(step->grading, "Buck2 did not say that it verified the toolchain tree ", text_of(trees[i]));
        }
        if (!verification->was_run) {
            *mismatch = (struct mismatch){.step = "verify-served-from-cache", .errors = verification->target};
        }
    }
    return true;
}

static bool verify(const struct grading *grading, const char *tree, struct mismatch *mismatch)
{
    struct step fetch = {.grading = grading, .tree = tree, .name = "fetch", .suffix = "_ref"};
    struct step check = {.grading = grading, .tree = tree, .name = "verify", .suffix = "_verified"};
    *mismatch = (struct mismatch){.step = NULL};
    if (!run_step(&fetch)) {
        return false;
    }
    if (fetch.code != 0) {
        *mismatch = (struct mismatch){.step = fetch.name, .code = fetch.code, .errors = fetch.errors};
        keep_first_failure(&fetch, mismatch);
        return true;
    }
    if (!run_step(&check)) {
        return false;
    }
    if (check.code == 0) {
        return check_verifications(&check, mismatch);
    }
    *mismatch = (struct mismatch){.step = check.name, .code = check.code, .errors = check.errors};
    keep_first_failure(&check, mismatch);
    return true;
}

static struct text message_of(const struct grading *grading, const struct mismatch *mismatch)
{
    struct buffer message;
    size_t skipped = mismatch->errors.length > STDERR_TAIL ? mismatch->errors.length - STDERR_TAIL : 0;
    buffer_start(&message, grading->arena);
    buffer_add_string(&message, "TOOLCHAIN VERIFICATION FAILED (");
    buffer_add_string(&message, mismatch->step);
    buffer_add_string(&message, ", exit ");
    buffer_add_signed(&message, mismatch->code);
    buffer_add_string(&message, "): the cached toolchain tree is not byte-identical to toolchains/*.manifest, or could not be checked. Not re-fetching.\n");
    buffer_add_text(&message, layout_replaced(grading->arena, text_from(mismatch->errors, skipped)));
    return buffer_text(&message);
}

static void add_mismatch(const struct grading *grading, const struct mismatch *mismatch, struct gate_result *result)
{
    struct arena *arena = grading->arena;
    const struct verification *verification = mismatch->verification;
    struct json_value *finding = result_add_finding(arena, result, "toolchain-mismatch", SEVERITY_ERROR);
    struct json_value *none = json_new(arena, JSON_NULL);
    json_put_literal(arena, finding, "manifest",
                     mismatch->tree == NULL ? none : json_string(arena, buffer_wrapped(arena, "toolchains/", text_of(mismatch->tree), ".manifest")));
    json_put_literal(arena, finding, "first_difference", first_difference(arena, verification));
    json_put_literal(arena, finding, "step", json_literal(arena, mismatch->step));
    json_put_literal(arena, finding, "exit_code", json_integer(arena, mismatch->code));
    json_put_literal(arena, finding, "verifier_exit_code", verification == NULL ? none : json_integer(arena, verification->code));
    json_put_text(arena, result->metadata, "stderr_tail", message_of(grading, mismatch));
}

static bool add_manifests(const struct grading *grading, struct gate_result *result)
{
    struct arena *arena = grading->arena;
    struct json_value *manifests = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < TREE_COUNT; i++) {
        struct text name = buffer_wrapped(arena, "toolchains/", text_of(trees[i]), ".manifest");
        struct json_value *manifest = json_new(arena, JSON_OBJECT);
        struct text data;
        if (!file_read(arena, directory_join(arena, tree_path(grading, "tree", "gate"), name), &data, grading->failure)) {
            return false;
        }
        json_put_text(arena, manifest, "path", name);
        json_put_text(arena, manifest, "sha256", sha256_text(arena, data));
        json_append(arena, manifests, manifest);
    }
    json_put_literal(arena, result_add_finding(arena, result, "toolchain-verified", SEVERITY_INFO), "manifests", manifests);
    return true;
}

bool toolchain_gate_run(const struct grading *grading, struct gate_result *result)
{
    struct arena *arena = grading->arena;
    struct mismatch mismatch;
    result_start(arena, result, text_of("toolchain"));
    if (!grading->options.uncached) {
        json_put_literal(arena, result_add_finding(arena, result, "toolchain-not-verified", SEVERITY_INFO), "reason", json_literal(arena, "cached grade"));
        json_put_literal(arena, result->metadata, "verified", json_boolean(arena, false));
        return true;
    }
    if (!verify(grading, "tree", &mismatch)) {
        return false;
    }
    json_put_literal(arena, result->metadata, "verified", json_boolean(arena, mismatch.step == NULL));
    if (mismatch.step != NULL) {
        add_mismatch(grading, &mismatch, result);
        return true;
    }
    return add_manifests(grading, result);
}

bool toolchain_require_verified(const struct grading *grading, const char *tree)
{
    struct mismatch mismatch;
    if (!grading->options.uncached) {
        return true;
    }
    if (!verify(grading, tree, &mismatch)) {
        return false;
    }
    return mismatch.step == NULL || grading_refuse(grading, "toolchain re-check failed after the toolchain gate: ", message_of(grading, &mismatch));
}
