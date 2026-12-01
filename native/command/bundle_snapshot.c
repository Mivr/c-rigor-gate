#include "bundle_snapshot.h"

#include "bundle_copy.h"
#include "json_write.h"
#include "oracle.h"
#include "pyrepr.h"
#include "sha256.h"

struct digested {
    const char *manifest;
    const char *directory;
    struct text bytes;
    const struct bundle_files *files;
};

static void add_entry(struct arena *arena, struct json_value *entries, struct buffer *path, struct text bytes)
{
    struct json_value *entry = json_new(arena, JSON_ARRAY);
    json_append(arena, entry, json_string(arena, buffer_text(path)));
    json_append(arena, entry, json_string(arena, sha256_text(arena, bytes)));
    json_append(arena, entries, entry);
}

static bool digest_bundle(struct judge_context *context, const struct digested *bundle, struct json_value **digest)
{
    struct arena *arena = context->arena;
    struct json_value *entries = json_new(arena, JSON_ARRAY);
    struct buffer path;
    struct text bytes;
    buffer_start(&path, arena);
    buffer_add_string(&path, bundle->manifest);
    add_entry(arena, entries, &path, bundle->bytes);
    for (size_t i = 0; i < bundle->files->count; i++) {
        buffer_start(&path, arena);
        buffer_add_string(&path, bundle->directory);
        buffer_add_text(&path, bundle->files->items[i].path);
        add_entry(arena, entries, &path, bundle->files->items[i].data);
    }
    if (!json_canonical_bytes(arena, entries, &bytes, context->failure)) {
        return false;
    }
    *digest = json_string(arena, sha256_text(arena, bytes));
    return true;
}

bool bundle_snapshot_witness(struct judge_context *context, struct copied_file place, struct witness_bundle *bundle, struct json_value **digest)
{
    struct bundle_source copy = {place.destination, 0};
    *digest = json_new(context->arena, JSON_NULL);
    if (place.source == NULL) {
        return true;
    }
    if (!bundle_copy_tree(judge_access(context), place, "witness bundle") || !witness_bundle_load(context, copy, bundle)) {
        return false;
    }
    const struct digested digested = {"witness.toml", "files/", bundle->manifest, &bundle->files};
    return digest_bundle(context, &digested, digest);
}

static bool refuse_product(struct judge_context *context, const char *what, struct text given, struct text expected)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, what);
    buffer_add_string(&message, " is for product ");
    pyrepr_text(&message, given);
    buffer_add_string(&message, ", not ");
    pyrepr_text(&message, expected);
    return judge_internal_error(context, buffer_text(&message));
}

static bool check_perf(struct judge_context *context, const struct perf_bundle *bundle, const struct perf_expected *expected)
{
    if (!text_equal(bundle->product, expected->product)) {
        return refuse_product(context, "perf bundle", bundle->product, expected->product);
    }
    for (size_t i = 0; i < bundle->count; i++) {
        if (!text_set_has(&expected->listed, bundle->targets[i].module)) {
            struct buffer message;
            buffer_start(&message, context->arena);
            buffer_add_string(&message, "perf target ");
            buffer_add_text(&message, bundle->targets[i].ident);
            buffer_add_string(&message, ": module ");
            buffer_add_text(&message, bundle->targets[i].module);
            buffer_add_string(&message, " is not in the product policy");
            return judge_internal_error(context, buffer_text(&message));
        }
    }
    return true;
}

bool bundle_snapshot_perf(struct judge_context *context, struct copied_file place, const struct perf_expected *expected, struct json_value **digest)
{
    struct bundle_source copy = {place.destination, 0};
    struct perf_bundle bundle;
    *digest = json_new(context->arena, JSON_NULL);
    if (place.source == NULL) {
        return true;
    }
    if (!bundle_copy_tree(judge_access(context), place, "perf bundle") || !perf_bundle_load(context, copy, &bundle) ||
        !check_perf(context, &bundle, expected)) {
        return false;
    }
    const struct digested digested = {"perf.toml", "", bundle.manifest, &bundle.files};
    return digest_bundle(context, &digested, digest);
}

bool bundle_snapshot_oracle(struct judge_context *context, struct copied_file place, struct text product, struct json_value **digest)
{
    struct oracle_run *run = oracle_start(context);
    struct text hash;
    *digest = json_new(context->arena, JSON_NULL);
    if (place.source == NULL) {
        return true;
    }
    if (run == NULL || !bundle_copy_tree(judge_access(context), place, "oracle bundle") || !oracle_load_bundle(run, place.destination, 0)) {
        return false;
    }
    if (!text_equal(run->product, product)) {
        return refuse_product(context, "oracle bundle", run->product, product);
    }
    if (!oracle_digest(run, &hash)) {
        return false;
    }
    *digest = json_string(context->arena, hash);
    return true;
}
