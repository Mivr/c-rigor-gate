#include "verdict_snapshot.h"

#include "baselines.h"
#include "baselines_snapshot.h"
#include "directory.h"
#include "files.h"
#include "gate_files.h"
#include "native_text.h"
#include "verdict_copy.h"

#include <string.h>

struct product_file {
    const char *name;
    const char *hash;
};

static const struct product_file product_files[] = {
    {"product.toml", "product_toml_sha256"},
    {"policy.toml", "policy_sha256"},
    {"expected-tests.json", "expected_tests_sha256"},
    {"expected-tests.previous.json", "expected_tests_previous_sha256"},
    {"ram-budget.toml", "ram_budget_sha256"},
    {"architecture.toml", "architecture_sha256"},
    {"fuzz-regressions.json", "fuzz_regressions_sha256"},
    {"decoupling.toml", "decoupling_sha256"},
    {"decoupling-baseline.toml", "decoupling_baseline_sha256"},
    {"sim.toml", "sim_spec_sha256"},
    {"sim-regressions.json", "sim_regressions_sha256"},
    {"sim-salt.public", NULL},
    {"oracle-policy.toml", "oracle_policy_sha256"},
    {"oracle-normalise.toml", "oracle_normalise_sha256"},
    {"oracle-excluded.toml", "oracle_excluded_sha256"},
    {"scopes.toml", NULL},
};

struct snapshot {
    struct pyaccess access;
    const char *base;
    struct verdict_sources *sources;
    struct json_value *hashes;
};

static const char *inside(const struct snapshot *snapshot, const char *directory, const char *name)
{
    return directory_join(snapshot->access.arena, directory, text_of(name));
}

static void bind(const struct snapshot *snapshot, const char *key, struct json_value *digest)
{
    if (key != NULL) {
        json_put_literal(snapshot->access.arena, snapshot->hashes, key, digest);
    }
}

static bool copy_task(const struct snapshot *snapshot)
{
    const char *copy = inside(snapshot, snapshot->base, "TASK.toml");
    struct json_value *digest = NULL;
    if (!verdict_copy_file(snapshot->access, (struct copied_file){snapshot->sources->task, copy}, &digest)) {
        return false;
    }
    bind(snapshot, "task_sha256", digest);
    snapshot->sources->task = copy;
    return true;
}

static bool copy_product(const struct snapshot *snapshot, const char *product_directory)
{
    const char *copies = inside(snapshot, snapshot->base, "product");
    for (size_t i = 0; i < sizeof product_files / sizeof product_files[0]; i++) {
        const char *name = product_files[i].name;
        struct copied_file file = {inside(snapshot, product_directory, name), inside(snapshot, copies, name)};
        struct json_value *digest = NULL;
        if (!verdict_copy_file(snapshot->access, file, &digest)) {
            return false;
        }
        bind(snapshot, product_files[i].hash, digest);
    }
    snapshot->sources->product = inside(snapshot, copies, "product.toml");
    return true;
}

static bool copy_baselines(const struct snapshot *snapshot, const char *product_directory)
{
    struct arena *arena = snapshot->access.arena;
    const char *copy = inside(snapshot, snapshot->base, baselines_directory);
    struct text digest;
    if (!baselines_snapshot(snapshot->access, product_directory, copy, &digest)) {
        return false;
    }
    snapshot->sources->baselines = digest.length > 0 ? copy : NULL;
    bind(snapshot, "baselines_sha256", digest.length > 0 ? json_string(arena, digest) : json_new(arena, JSON_NULL));
    return true;
}

static bool copy_salt(const struct snapshot *snapshot)
{
    const char *copy = inside(snapshot, snapshot->base, "sim-salt");
    const char *public_copy = inside(snapshot, inside(snapshot, snapshot->base, "product"), "sim-salt.public");
    struct json_value *digest = NULL;
    if (!verdict_copy_salt(snapshot->access, snapshot->sources->sim_salt, (struct copied_file){public_copy, copy}, &digest)) {
        return false;
    }
    bind(snapshot, "sim_salt_id", digest);
    snapshot->sources->sim_salt = snapshot->sources->sim_salt != NULL ? copy : NULL;
    return true;
}

static bool copy_approvals(const struct snapshot *snapshot)
{
    const char *copy = inside(snapshot, snapshot->base, "approvals");
    struct json_value *digest = NULL;
    if (!verdict_copy_approvals(snapshot->access, (struct copied_file){snapshot->sources->approvals, copy}, &digest)) {
        return false;
    }
    bind(snapshot, "approvals_sha256", digest);
    snapshot->sources->approvals = snapshot->sources->approvals != NULL ? copy : NULL;
    return true;
}

static bool copy_trust_file(const struct snapshot *snapshot, const char *name, const char **source, const char *hash)
{
    struct pyaccess access = snapshot->access;
    const char *copy = inside(snapshot, snapshot->base, name);
    struct json_value *digest = NULL;
    if (!verdict_copy_file(access, (struct copied_file){*source, copy}, &digest)) {
        return false;
    }
    if (digest->kind == JSON_NULL) {
        struct buffer message;
        buffer_start(&message, access.arena);
        buffer_add_string(&message, "cannot snapshot ");
        buffer_add_string(&message, name);
        buffer_add_string(&message, " (");
        buffer_add_text(&message, native_text_decode(access.arena, *source));
        buffer_add_byte(&message, ')');
        return pyaccess_raise(access, "InternalError", buffer_text(&message));
    }
    bind(snapshot, hash, digest);
    *source = copy;
    return true;
}

static bool copy_signers(const struct snapshot *snapshot, const char *name, const char **source, const char *hash)
{
    bool given = *source != NULL && (*source)[0] != '\0';
    return (given || gate_files_path((struct signing){snapshot->access.arena, snapshot->access.failure}, name, source)) &&
           copy_trust_file(snapshot, name, source, hash);
}

bool verdict_snapshot(struct pyaccess access, const char *work, struct verdict_sources *sources, struct json_value **hashes)
{
    struct snapshot snapshot = {access, directory_join(access.arena, work, text_of("inputs")), sources, json_new(access.arena, JSON_OBJECT)};
    const char *product_directory = path_parent(access.arena, sources->product);
    *hashes = snapshot.hashes;
    return files_make_directories(access.arena, snapshot.base, false, access.failure) && copy_task(&snapshot) &&
           copy_product(&snapshot, product_directory) && copy_baselines(&snapshot, product_directory) && copy_salt(&snapshot) &&
           copy_approvals(&snapshot) && copy_signers(&snapshot, "allowed_signers", &sources->allowed_signers, "allowed_signers_sha256") &&
           copy_trust_file(&snapshot, "order.txt", &sources->order_file, "order_sha256") &&
           copy_trust_file(&snapshot, "check-classes.toml", &sources->check_classes, "check_classes_sha256") &&
           copy_signers(&snapshot, "human_signers", &sources->human_signers, NULL);
}
