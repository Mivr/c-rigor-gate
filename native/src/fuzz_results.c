#include "fuzz.h"

#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "json_write.h"
#include "pycheck.h"
#include "sha256.h"

#include <string.h>

static const char *const stats_keys[] = {"runs_done", "corpus_files", "replayed", "phase", "reproducer_sha256", "budget", "tier_budget"};
static const char *const counted[] = {"runs_done", "corpus_files", "replayed", "budget", "tier_budget"};
static const char *const suffixes[] = {".stats.json", ".verdict", ".report", ".replayed", ".crash"};

static bool stats_counts(struct fuzz_run *run, const char *path, const struct json_value *stats)
{
    for (size_t i = 0; i < sizeof counted / sizeof counted[0]; i++) {
        if (!json_is_natural(json_get_literal(stats, counted[i]))) {
            const char *why = fuzz_why(run->context->arena, "", text_of(counted[i]), " must be a non-negative integer");
            return fuzz_fail(run->context, text_of(path), why);
        }
    }
    const struct json_value *phase = json_get_literal(stats, "phase");
    if (!json_is_string(phase, "replay") && !json_is_string(phase, "budget")) {
        return fuzz_fail(run->context, text_of(path), "phase must be replay or budget");
    }
    const struct json_value *sha = json_get_literal(stats, "reproducer_sha256");
    if (sha->kind != JSON_STRING || (sha->string.length > 0 && !regex_fullmatch(&run->patterns.sha, sha->string))) {
        return fuzz_fail(run->context, text_of(path), "reproducer_sha256 must be empty or a lowercase sha256");
    }
    if (json_integer_compare(json_get_literal(stats, "replayed"), json_get_literal(stats, "corpus_files")) > 0) {
        return fuzz_fail(run->context, text_of(path), "replayed exceeds corpus_files");
    }
    return true;
}

static bool budget_bounded(const struct fuzz_run *run, const struct json_value *stats)
{
    const struct json_value *budget = json_get_literal(stats, "budget");
    const struct json_value *tier = json_get_literal(stats, "tier_budget");
    bool known = json_number_equals(tier, FUZZ_MERGE_RUNS) || json_number_equals(tier, FUZZ_NIGHTLY_RUNS);
    bool wanted = run->tier_budget == 0 || json_number_equals(tier, run->tier_budget);
    return known && wanted && !json_natural_below(budget, FUZZ_FLOOR_RUNS) && json_integer_compare(budget, tier) <= 0;
}

static bool load_stats(struct fuzz_run *run, const char *path, const struct json_value **stats)
{
    struct json_value *document = NULL;
    struct name_list keys = {stats_keys, sizeof stats_keys / sizeof stats_keys[0]};
    if (!results_json(run->context, path, true, &document)) {
        return false;
    }
    if (document->kind != JSON_OBJECT || document->count != keys.count || !pycheck_exact_keys(document, keys)) {
        return fuzz_fail(run->context, text_of(path),
                         "must be an object with exactly the keys ['budget', 'corpus_files', 'phase', 'replayed', "
                         "'reproducer_sha256', 'runs_done', 'tier_budget']");
    }
    *stats = document;
    if (!stats_counts(run, path, document)) {
        return false;
    }
    const char *why = "budget must be in [10000, tier_budget], and tier_budget the budget of the grade's tier (200000 at merge, 2000000 at nightly)";
    return budget_bounded(run, document) || fuzz_fail(run->context, text_of(path), why);
}

static bool load_verdict(struct fuzz_run *run, const char *path, bool *passed)
{
    struct text verdict;
    if (!results_text(run->context, path, &verdict)) {
        return false;
    }
    while (verdict.length > 0 && verdict.bytes[verdict.length - 1] == '\n') {
        verdict.length--;
    }
    if (!regex_fullmatch(&run->patterns.verdict, verdict)) {
        return fuzz_fail(run->context, text_of(path), "must be 'pass' or 'fail rc=N'");
    }
    *passed = text_is(verdict, "pass");
    return true;
}

static bool crash_matches(struct fuzz_run *run, const char *crash, struct text expected, bool *matches)
{
    struct text data;
    if (!file_read(run->context->arena, crash, &data, run->context->failure)) {
        return false;
    }
    struct buffer digest;
    buffer_start(&digest, run->context->arena);
    if (data.length > 0) {
        sha256_hex(&digest, data);
    }
    *matches = text_equal(buffer_text(&digest), expected);
    return true;
}

static const char *inconsistency(const struct fuzz_result *result, const struct json_value *stats)
{
    bool full = json_integer_compare(json_get_literal(stats, "replayed"), result->corpus_files) == 0;
    bool budget = text_is(result->phase, "budget");
    if (result->passed && json_integer_compare(result->runs_done, result->budget) > 0) {
        return "a passing verdict with more runs_done than its budget";
    }
    if (result->passed && (result->reproducer.length > 0 || !budget || !full)) {
        return "a passing verdict with a reproducer, a replay stop or a partial replay";
    }
    return !result->passed && budget && !full ? "a budget-phase stop with a partial replay" : NULL;
}

static bool check_consistent(struct fuzz_run *run, const struct fuzz_result *result, const struct json_value *stats,
                             const char *crash)
{
    const char *why = inconsistency(result, stats);
    if (why != NULL) {
        return fuzz_fail(run->context, result->label, why);
    }
    bool matches = true;
    if (crash != NULL && !crash_matches(run, crash, result->reproducer, &matches)) {
        return false;
    }
    return matches || fuzz_fail(run->context, result->label, "the crash file does not match reproducer_sha256");
}

static struct text *line_slots(struct arena *arena, struct text text)
{
    size_t lines = 1;
    for (size_t i = 0; i < text.length; i++) {
        lines += text.bytes[i] == '\n' ? 1 : 0;
    }
    return arena_allocate(arena, (lines + 1) * sizeof(struct text));
}

static bool replayed_lines(struct fuzz_run *run, struct text text, const struct json_value *count, struct text_set *set)
{
    struct text *items = line_slots(run->context->arena, text);
    size_t found = 0;
    size_t start = 0;
    for (size_t i = 0; i <= text.length; i++) {
        if (i == text.length || text.bytes[i] == '\n') {
            items[found].bytes = text.bytes + start;
            items[found++].length = i - start;
            start = i + 1;
        }
    }
    found -= items[found - 1].length == 0 ? 1 : 0;
    bool valid = count->digits.length == 0 && (unsigned long long)count->integer == found;
    for (size_t i = 0; valid && i < found; i++) {
        valid = regex_fullmatch(&run->patterns.sha, items[i]);
    }
    text_set_build(run->context->arena, items, found, set);
    return valid;
}

static bool load_replayed(struct fuzz_run *run, const char *path, const struct json_value *count, struct text_set *set)
{
    struct text text;
    if (!results_text(run->context, path, &text)) {
        return false;
    }
    if (replayed_lines(run, text, count, set)) {
        return true;
    }
    struct buffer why;
    buffer_start(&why, run->context->arena);
    json_write_canonical(&why, count, run->context->failure);
    const char *message = fuzz_why(run->context->arena, "must list exactly ", buffer_text(&why), " sha256 values, one per line");
    return fuzz_fail(run->context, text_of(path), message);
}

static void take_stats(struct fuzz_result *result, const struct json_value *stats)
{
    result->runs_done = json_get_literal(stats, "runs_done");
    result->budget = json_get_literal(stats, "budget");
    result->tier_budget = json_get_literal(stats, "tier_budget");
    result->corpus_files = json_get_literal(stats, "corpus_files");
    result->phase = json_get_literal(stats, "phase")->string;
    result->reproducer = json_get_literal(stats, "reproducer_sha256")->string;
}

static bool load_result(struct fuzz_run *run, const char *directory, const struct results_entry *entry, struct fuzz_result *result)
{
    const struct json_value *stats = NULL;
    struct arena *arena = run->context->arena;
    memset(result, 0, sizeof *result);
    result->label = entry->label;
    if (!load_stats(run, results_path(arena, directory, entry->ident, ".stats.json"), &stats) ||
        !load_verdict(run, results_path(arena, directory, entry->ident, ".verdict"), &result->passed)) {
        return false;
    }
    take_stats(result, stats);
    char *crash = results_path(arena, directory, entry->ident, ".crash");
    struct text report;
    if (!check_consistent(run, result, stats, path_lexists(crash) ? crash : NULL)) {
        return false;
    }
    if (!result->passed && (!results_text(run->context, results_path(arena, directory, entry->ident, ".report"), &report) ||
                            !fuzz_top_frame(run, report, result))) {
        return false;
    }
    return load_replayed(run, results_path(arena, directory, entry->ident, ".replayed"), json_get_literal(stats, "replayed"),
                         &result->replayed);
}

bool fuzz_load_results(struct fuzz_run *run, const char *directory)
{
    struct results_spec spec = {"fuzz", suffixes, sizeof suffixes / sizeof suffixes[0], 0, true, true};
    struct results_index index;
    if (!results_dir_load(run->context, &spec, directory, &index)) {
        return false;
    }
    run->results.items = arena_allocate(run->context->arena, (index.count + 1) * sizeof *run->results.items);
    run->results.count = index.count;
    for (size_t i = 0; i < index.count; i++) {
        if (!load_result(run, directory, &index.entries[i], &run->results.items[i])) {
            return false;
        }
    }
    return true;
}
