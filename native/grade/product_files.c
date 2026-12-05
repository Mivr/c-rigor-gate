#define _POSIX_C_SOURCE 200809L

#include "product_files.h"

#include "directory.h"
#include "file_io.h"
#include "left_to_judge.h"

#include <errno.h>
#include <sys/stat.h>

static const char *const names[] = {"product.toml",         "policy.toml",           "ram-budget.toml",
                                    "expected-tests.json",  "expected-tests.previous.json", "architecture.toml",
                                    "decoupling.toml",      "decoupling-baseline.toml", "fuzz-regressions.json",
                                    "sim.toml",             "sim-regressions.json",  "sim-salt.public",
                                    "oracle-policy.toml",   "oracle-normalise.toml", "oracle-excluded.toml", "scopes.toml",
                                    "catalogs.toml"};

enum { NAME_COUNT = sizeof names / sizeof names[0] };

bool product_files_list(struct grading *grading)
{
    struct directory_listing copies;
    const char *place = path_parent(grading->arena, grading->sources.product);
    return directory_list(grading->arena, place, &copies, grading->failure) &&
           text_set_build(grading->arena, copies.names, copies.count, &grading->given);
}

static bool is_there(const struct grading *grading, const char *path, bool *there)
{
    struct stat status;
    *there = lstat(path, &status) == 0;
    return *there || errno == ENOENT || file_os_error(grading->arena, errno, path, grading->failure);
}

const char *product_files_salt(const struct grading *grading)
{
    return json_get_literal(grading->hashes, "sim_salt_id")->kind == JSON_STRING ? grading_path(grading, "inputs/sim-salt") : NULL;
}

static bool check_salt(const struct grading *grading)
{
    bool is_given = grading->sources.sim_salt != NULL || text_set_has(&grading->given, text_of("sim-salt.public"));
    return !is_given || product_files_salt(grading) != NULL || grading_refuse(grading, "the salt of the simulation was not copied", text_of(""));
}

bool product_files_take(struct grading *grading, const char *directory)
{
    if (!product_files_list(grading)) {
        return false;
    }
    for (size_t i = 0; i < NAME_COUNT; i++) {
        const char *path = directory_join(grading->arena, directory, text_of(names[i]));
        bool there = false;
        if (!is_there(grading, path, &there)) {
            return false;
        }
        if (there && !text_set_has(&grading->given, text_of(names[i]))) {
            return grading_refuse(grading, "cannot copy what is beside product.toml, it must be a readable regular file: ", text_of(path));
        }
    }
    return check_salt(grading);
}

const char *product_files_find(const struct grading *grading, const char *name)
{
    return text_set_has(&grading->given, text_of(name)) ? grading_beside_product(grading, name) : NULL;
}

bool product_files_decoupling(const struct grading *grading, struct decoupling_config *config)
{
    const struct decoupling_product product = {grading->sources.product, 0};
    struct failure problem;
    failure_clear(&problem);
    if (product_files_find(grading, "decoupling.toml") == NULL) {
        return false;
    }
    if (decoupling_config_for_product(grading->arena, product, config, &problem) && config->declared) {
        return true;
    }
    failure_raise(&problem, "InternalError", text_of("decoupling.toml is gone"));
    left_to_judge_note(grading, "decoupling", &problem);
    return false;
}
