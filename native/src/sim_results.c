#include "sim.h"

#include "directory.h"
#include "file_io.h"
#include "results_dir.h"

#include <string.h>

enum { REQUIRED_SUFFIXES = 5, TRACE_LIMIT = 65536 };

static const char *const suffixes[] = {".stats.json",     ".verdict",       ".report",   ".hashes",
                                       ".release.hashes", ".failure.trace", ".soak.json"};
static const char *const verdict_only[] = {"sim-vacuous", "sim-no-seeds", "sim-world-error"};

static bool rule_failed(const struct json_value *failures, struct text rule)
{
    for (size_t i = 0; i < failures->count; i++) {
        if (text_equal(json_get_literal(failures->items[i], "rule")->string, rule)) {
            return true;
        }
    }
    return false;
}

static bool check_verdict(struct sim_run *run, const struct sim_result *result, struct text verdict)
{
    struct name_list alone = {verdict_only, sizeof verdict_only / sizeof verdict_only[0]};
    if (text_is(verdict, "pass")) {
        return result->failures->count == 0 ||
               sim_fail(run->context, sim_name(result->label), sim_word("a passing verdict with failures in the stats"));
    }
    struct text rule = text_after_last(verdict, ' ');
    if (pycheck_name_in(rule, alone) || rule_failed(result->failures, rule)) {
        return true;
    }
    return sim_fail(run->context, sim_name(result->label), (struct sim_words){"the verdict names ", rule, ", which no failure row shows"});
}

static bool load_verdict(struct sim_run *run, const char *path, const struct sim_result *result)
{
    struct text verdict;
    if (!results_text(run->context, path, &verdict)) {
        return false;
    }
    while (verdict.length > 0 && verdict.bytes[verdict.length - 1] == '\n') {
        verdict.length--;
    }
    if (!regex_fullmatch(&run->patterns.verdict, verdict)) {
        return sim_fail(run->context, sim_word(path), sim_word("must be 'pass' or 'fail sim-<rule>'"));
    }
    return check_verdict(run, result, verdict);
}

static bool load_extras(struct sim_run *run, const char *trace, const char *soak, struct sim_result *result)
{
    if (file_exceeds(trace, TRACE_LIMIT)) {
        return sim_fail(run->context, sim_word(trace), sim_word("larger than 65536 bytes"));
    }
    if (!path_lexists(soak)) {
        return true;
    }
    if (!sim_load_soak(run, soak, result)) {
        return false;
    }
    return json_get_literal(result->stats, "soak") == NULL ||
           sim_fail(run->context, sim_name(result->label), sim_word("a soak in the stats and a soak file"));
}

static bool load_result(struct sim_run *run, const char *directory, const struct results_entry *entry, struct sim_result *result)
{
    struct text report;
    char **paths = arena_allocate(run->context->arena, sizeof suffixes);
    for (size_t i = 0; i < sizeof suffixes / sizeof suffixes[0]; i++) {
        paths[i] = results_path(run->context->arena, directory, entry->ident, suffixes[i]);
    }
    memset(result, 0, sizeof *result);
    result->label = entry->label;
    if (!sim_load_stats(run, paths[0], &result->stats)) {
        return false;
    }
    result->failures = json_get_literal(result->stats, "failures");
    return load_verdict(run, paths[1], result) && results_text(run->context, paths[2], &report) &&
           load_extras(run, paths[5], paths[6], result) && sim_load_hashes(run, paths[3], &result->rows) &&
           sim_load_hashes(run, paths[4], &result->release);
}

bool sim_load_results(struct sim_run *run, const char *directory)
{
    struct results_spec spec = {"sim", suffixes, sizeof suffixes / sizeof suffixes[0], REQUIRED_SUFFIXES, false, false};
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
