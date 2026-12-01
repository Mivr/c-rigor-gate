#include "oracle.h"

#include "buffer.h"
#include "bundle_files.h"
#include "file_io.h"
#include "grade_policy.h"
#include "pyrepr.h"
#include "sha256.h"

#include <stdlib.h>
#include <string.h>

enum { MAX_TRACES = 100000, SHOWN_NAMES = 3 };

static const char manifest_name[] = "oracle.toml";
static const char files_name[] = "files";
static const char suffix[] = ".trace";
static const char *const top_keys[] = {"product", "origin", "produced_from", "trace"};
static const char *const trace_keys[] = {"sha256", "steps"};

struct listed_trace {
    struct text ident;
    struct text sha;
    const struct json_value *steps;
};

struct bundle_load {
    struct oracle_run *run;
    struct bundle_reader reader;
    const char *root;
    struct listed_trace *listed;
    size_t count;
};

static bool fail(struct oracle_run *run, const char *why)
{
    return oracle_fail(run->context, text_of(manifest_name), text_of(why));
}

static bool fail_trace(struct oracle_run *run, const char *before, struct text ident, const char *after)
{
    return oracle_fail(run->context, text_of(manifest_name), buffer_wrapped(run->context->arena, before, ident, after));
}

static bool top_string(struct oracle_run *run, const struct json_value *document, const char *key, const char *why)
{
    const struct json_value *value = json_get_literal(document, key);
    return (value->kind == JSON_STRING && value->string.length > 0) || fail(run, why);
}

static bool bad_ident(struct oracle_run *run, struct text ident)
{
    struct buffer shown;
    buffer_start(&shown, run->context->arena);
    pyrepr_text(&shown, ident);
    return fail_trace(run, "bad trace id ", buffer_text(&shown), "");
}

static bool read_listed(struct oracle_run *run, const struct json_member *member, const struct regex *sha, struct listed_trace *listed)
{
    if (!regex_fullmatch(&run->patterns.trace, member->key)) {
        return bad_ident(run, member->key);
    }
    if (member->value->kind != JSON_OBJECT || member->value->count != 2 || !pycheck_exact_keys(member->value, (struct name_list){trace_keys, 2})) {
        return fail_trace(run, "trace ", member->key, " must have exactly the keys sha256, steps");
    }
    const struct json_value *digest = json_get_literal(member->value, "sha256");
    if (digest->kind != JSON_STRING || !regex_fullmatch(sha, digest->string)) {
        return fail_trace(run, "trace ", member->key, " sha256 must be 64 lowercase hex");
    }
    *listed = (struct listed_trace){member->key, digest->string, json_get_literal(member->value, "steps")};
    return json_is_natural(listed->steps) ||
           oracle_fail(run->context, buffer_wrapped(run->context->arena, "oracle.toml trace ", member->key, " steps"),
                       text_of("must be a non-negative integer"));
}

static bool read_traces(struct bundle_load *load, const struct json_value *table)
{
    struct oracle_run *run = load->run;
    struct regex sha;
    if (table->kind != JSON_OBJECT || table->count == 0 || table->count > MAX_TRACES) {
        return fail(run, "[trace] must list at least one trace");
    }
    if (!regex_compile(run->context->arena, "[0-9a-f]{64}", &sha)) {
        return false;
    }
    load->listed = arena_allocate(run->context->arena, (table->count + 1) * sizeof *load->listed);
    for (size_t i = 0; i < table->count; i++) {
        if (!read_listed(run, &table->members[i], &sha, &load->listed[i])) {
            return false;
        }
    }
    load->count = table->count;
    return true;
}

static bool produced_from(struct oracle_run *run, const struct json_value *document)
{
    struct regex commit;
    if (!top_string(run, document, "produced_from", "produced_from must be a non-empty string") ||
        !regex_compile(run->context->arena, "[0-9a-f]{40}", &commit)) {
        return false;
    }
    return regex_fullmatch(&commit, json_get_literal(document, "produced_from")->string) ||
           fail(run, "produced_from must be 40 lowercase hex");
}

static bool parse_manifest(struct bundle_load *load, struct toml_input input)
{
    struct oracle_run *run = load->run;
    struct json_value *document = NULL;
    struct toml_wrap wrap = {manifest_name, " is not valid UTF-8 TOML: ", true};
    struct name_list keys = {top_keys, sizeof top_keys / sizeof top_keys[0]};
    if (!grade_policy_toml(run->context, &wrap, input, &document)) {
        return false;
    }
    if (document->count != keys.count || !pycheck_exact_keys(document, keys)) {
        return fail(run, "must have exactly the keys origin, produced_from, product, trace");
    }
    run->product = json_get_literal(document, "product")->string;
    return produced_from(run, document) && read_traces(load, json_get_literal(document, "trace")) &&
           top_string(run, document, "product", "product must be a non-empty string") &&
           top_string(run, document, "origin", "origin must be a non-empty string");
}

static bool check_entries(struct bundle_load *load, const char *directory)
{
    struct directory_listing listing;
    if (!bundle_list(&load->reader, directory, &listing)) {
        return false;
    }
    if (listing.count == 2 && text_is(listing.names[0], files_name) && text_is(listing.names[1], manifest_name)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, load->run->context->arena);
    buffer_add_string(&message, "oracle bundle must hold exactly oracle.toml and files/, found ");
    pycheck_texts(&message, listing.names, listing.count);
    return judge_internal_error(load->run->context, buffer_text(&message));
}

static bool require_directory(struct bundle_load *load, const char *path, struct text message)
{
    enum bundle_kind kind = BUNDLE_SPECIAL;
    if (!bundle_kind_of(&load->reader, path, &kind)) {
        return false;
    }
    return kind == BUNDLE_DIRECTORY || judge_internal_error(load->run->context, message);
}

static void add_first(struct buffer *why, const struct text_set *names)
{
    pycheck_texts(why, names->items, names->count < SHOWN_NAMES ? names->count : SHOWN_NAMES);
}

static bool names_differ(struct bundle_load *load, const struct text_set *names, const struct text_set *wanted)
{
    struct arena *arena = load->run->context->arena;
    struct text_set extra = text_set_minus(arena, names, wanted);
    struct text_set missing = text_set_minus(arena, wanted, names);
    if (extra.count == 0 && missing.count == 0) {
        return false;
    }
    struct buffer why;
    buffer_start(&why, arena);
    buffer_add_string(&why, "files and [trace] differ (unlisted: ");
    add_first(&why, &extra);
    buffer_add_string(&why, "; missing: ");
    add_first(&why, &missing);
    buffer_add_byte(&why, ')');
    oracle_fail(load->run->context, text_of(files_name), buffer_text(&why));
    return true;
}

static bool check_files(struct bundle_load *load)
{
    struct arena *arena = load->run->context->arena;
    struct directory_listing listing;
    struct text_set names;
    struct text_set wanted;
    struct text *expected = arena_allocate(arena, (load->count + 1) * sizeof *expected);
    if (!bundle_list(&load->reader, load->root, &listing)) {
        return false;
    }
    for (size_t i = 0; i < load->count; i++) {
        expected[i] = buffer_wrapped(arena, "", load->listed[i].ident, suffix);
    }
    text_set_build(arena, listing.names, listing.count, &names);
    text_set_build(arena, expected, load->count, &wanted);
    return !names_differ(load, &names, &wanted);
}

static int compare_listed(const void *left, const void *right)
{
    return text_compare(((const struct listed_trace *)left)->ident, ((const struct listed_trace *)right)->ident);
}

static bool wrong_steps(struct oracle_run *run, const struct listed_trace *listed, size_t count)
{
    struct buffer why;
    buffer_start(&why, run->context->arena);
    buffer_add_string(&why, "oracle.toml says ");
    pyrepr_value(&why, listed->steps);
    buffer_add_string(&why, " steps, the file has ");
    buffer_add_unsigned(&why, count);
    return oracle_fail(run->context, listed->ident, buffer_text(&why));
}

static bool load_trace(struct bundle_load *load, const struct listed_trace *listed, struct oracle_trace *trace)
{
    struct oracle_run *run = load->run;
    struct arena *arena = run->context->arena;
    struct oracle_source source = {buffer_wrapped(arena, "trace ", listed->ident, ""), {"", 0}, false};
    const char *path = directory_join(arena, load->root, buffer_wrapped(arena, "", listed->ident, suffix));
    if (!bundle_read_regular(&load->reader, path, &source.data)) {
        return false;
    }
    if (!text_equal(sha256_text(arena, source.data), listed->sha)) {
        return oracle_fail(run->context, listed->ident, text_of("sha256 of the file is not the one oracle.toml lists"));
    }
    trace->ident = listed->ident;
    trace->sha = listed->sha;
    return oracle_parse_trace(run->context, &source, trace) &&
           (json_number_equals(listed->steps, (long long)trace->step_count) || wrong_steps(run, listed, trace->step_count));
}

static bool load_traces(struct bundle_load *load)
{
    struct oracle_traces *bundle = &load->run->bundle;
    qsort(load->listed, load->count, sizeof *load->listed, compare_listed);
    bundle->items = arena_allocate(load->run->context->arena, (load->count + 1) * sizeof *bundle->items);
    memset(bundle->items, 0, (load->count + 1) * sizeof *bundle->items);
    for (size_t i = 0; i < load->count; i++) {
        if (!load_trace(load, &load->listed[i], &bundle->items[i])) {
            return false;
        }
        bundle->count++;
    }
    return true;
}

bool oracle_load_bundle(struct oracle_run *run, const char *path, size_t extra_frames)
{
    struct arena *arena = run->context->arena;
    struct bundle_load load = {run, {run->context, "oracle bundle: ", "", false}, NULL, NULL, 0};
    struct toml_input input = {{"", 0}, extra_frames};
    if (path == NULL) {
        return true;
    }
    run->has_bundle = true;
    load.root = directory_join(arena, path, text_of(files_name));
    if (!require_directory(&load, path, buffer_wrapped(arena, "oracle bundle is not a directory (or is a symlink): ", text_of(path), "")) ||
        !check_entries(&load, path) ||
        !bundle_read_regular(&load.reader, directory_join(arena, path, text_of(manifest_name)), &input.bytes) ||
        !parse_manifest(&load, input) || !require_directory(&load, load.root, text_of("oracle bundle: files is not a directory"))) {
        return false;
    }
    run->bundle_sha = sha256_text(arena, input.bytes);
    return check_files(&load) && load_traces(&load);
}

static bool result_listed(const struct oracle_run *run, struct text name, const char *path, struct text *ident)
{
    if (!text_ends_with(name, text_of(suffix))) {
        return false;
    }
    *ident = (struct text){name.bytes, name.length - (sizeof suffix - 1)};
    return oracle_find(&run->bundle, *ident) != NULL && !text_set_has(&run->excluded.traces, *ident) && !path_is_link(path) &&
           file_is_regular(path);
}

static int compare_traces(const void *left, const void *right)
{
    return text_compare(((const struct oracle_trace *)left)->ident, ((const struct oracle_trace *)right)->ident);
}

static bool load_result(struct oracle_run *run, const char *directory, struct text name, struct oracle_trace *trace)
{
    struct oracle_source source = {name, {"", 0}, true};
    const char *path = directory_join(run->context->arena, directory, name);
    if (!result_listed(run, name, path, &trace->ident)) {
        return oracle_fail(run->context, text_of(path), text_of("not the output of a replayed trace of the bundle"));
    }
    return file_read(run->context->arena, path, &source.data, run->context->failure) && oracle_parse_trace(run->context, &source, trace);
}

bool oracle_load_results(struct oracle_run *run, const char *directory)
{
    struct directory_listing listing;
    if (!directory_exists(directory)) {
        return oracle_fail(run->context, text_of(directory), text_of("the results directory does not exist"));
    }
    if (!directory_list(run->context->arena, directory, &listing, run->context->failure)) {
        return false;
    }
    run->results.items = arena_allocate(run->context->arena, (listing.count + 1) * sizeof *run->results.items);
    memset(run->results.items, 0, (listing.count + 1) * sizeof *run->results.items);
    for (size_t i = 0; i < listing.count; i++) {
        if (!load_result(run, directory, listing.names[i], &run->results.items[i])) {
            return false;
        }
        run->results.count++;
    }
    qsort(run->results.items, run->results.count, sizeof *run->results.items, compare_traces);
    return true;
}
