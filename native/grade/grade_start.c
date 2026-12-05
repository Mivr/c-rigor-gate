#include "grade_start.h"

#include "bundle_snapshot.h"
#include "directory.h"
#include "file_io.h"
#include "files.h"
#include "gate_checkout.h"
#include "grade_end.h"
#include "grade_policy.h"
#include "product_files.h"
#include "product_layout.h"
#include "selection.h"
#include "tree_config.h"
#include "work_directory.h"

static bool remove_verdict(const struct grading *grading)
{
    struct arena *arena = grading->arena;
    const char *verdict = grading->options.verdict;
    return file_remove_if_present(arena, verdict, grading->failure) &&
           file_remove_if_present(arena, files_with_suffix(arena, verdict, ".sig"), grading->failure);
}

static bool take_sources(struct grading *grading)
{
    struct pyaccess access = {grading->arena, grading->failure};
    const char *product_directory = path_parent(grading->arena, grading->sources.product);
    return verdict_snapshot(access, grading->work, &grading->sources, &grading->hashes) && gate_checkout_check_copies(grading) &&
           product_files_take(grading, product_directory) &&
           file_read(grading->arena, grading->sources.order_file, &grading->order, grading->failure) &&
           file_read(grading->arena, grading->sources.check_classes, &grading->check_classes, grading->failure) &&
           product_load(&grading->command->context, grading->sources.product, &grading->product);
}

static struct copied_file place_of(const struct grading *grading, const char *source, const char *name)
{
    return (struct copied_file){source, grading_path(grading, name)};
}

static bool listed_modules(const struct grading *grading, struct perf_expected *expected)
{
    struct judge_context *context = &grading->command->context;
    const struct grade_policy_source policy = {grading_beside_product(grading, "policy.toml"), 0};
    struct json_value *document = NULL;
    expected->listed = (struct text_set){NULL, 0};
    return grading->options.perf == NULL ||
           (grade_policy_load(context, policy, &document) && grade_policy_labels(context, document, &expected->listed));
}

static void bind(const struct grading *grading, const char *name, struct json_value *digest)
{
    json_put_literal(grading->arena, grading->hashes, name, digest);
}

static bool take_bundles(struct grading *grading)
{
    struct judge_context *context = &grading->command->context;
    struct grade_options *options = &grading->options;
    const struct copied_file witness = place_of(grading, options->witness, "inputs/witness");
    const struct copied_file oracle = place_of(grading, options->oracle, "inputs/oracle");
    const struct copied_file perf = place_of(grading, options->perf, "inputs/perf");
    struct perf_expected expected = {grading->product.name, {NULL, 0}};
    struct json_value *digests[3] = {NULL, NULL, NULL};
    if (!bundle_snapshot_witness(context, witness, &grading->witness, &digests[0]) ||
        !bundle_snapshot_oracle(context, oracle, grading->product.name, &digests[1]) || !listed_modules(grading, &expected) ||
        !bundle_snapshot_perf(context, perf, &expected, &digests[2])) {
        return false;
    }
    bind(grading, "witness_sha256", digests[0]);
    bind(grading, "oracle_sha256", digests[1]);
    bind(grading, "perf_sha256", digests[2]);
    options->witness = witness.source == NULL ? NULL : witness.destination;
    options->oracle = oracle.source == NULL ? NULL : oracle.destination;
    options->perf = perf.source == NULL ? NULL : perf.destination;
    return true;
}

static bool given_cell_checked(const struct grading *grading)
{
    return !grading->options.cell_given || tree_config_check_cell(grading, grading->options.cell);
}

bool grade_start(struct grade *grade)
{
    struct grading *grading = grade->grading;
    return remove_verdict(grading) && given_cell_checked(grading) && work_directory_seal(grading) && gate_checkout_find(grading) &&
           work_directory_open(grading) && grade_end_begin(grading) && work_directory_clear(grading) && take_sources(grading) &&
           selection_make(grade) && take_bundles(grading);
}
