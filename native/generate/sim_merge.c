#include "sim_merge.h"

#include "file_io.h"
#include "json_read.h"
#include "json_write.h"
#include "output_file.h"
#include "pydigits.h"
#include "pylines.h"
#include "pynumber.h"
#include "pytext.h"
#include "pyvalue.h"
#include "report.h"
#include "sim_compare.h"
#include "sim_extras.h"
#include "sim_hashes.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <string.h>

enum option_index { OPTION_EXPECT, OPTION_OUT_STATS, OPTION_OUT_HASHES, OPTION_OUT_VERDICT, OPTION_SHARD };
enum { SHARD_FILES = 3, WORLD_PARTS = 3 };

static const struct option_spec option_specs[] = {
    {"--expect", OPTION_INTEGER, 1, true},    {"--out-stats", OPTION_VALUE, 1, true},       {"--out-hashes", OPTION_VALUE, 1, true},
    {"--out-verdict", OPTION_VALUE, 1, true}, {"--shard", OPTION_GROUP, SHARD_FILES, false},
};

static const struct option_parser parser = {
    "sim_merge.py",
    "usage: sim_merge.py [-h] --expect EXPECT --out-stats OUT_STATS --out-hashes\n"
    "                    OUT_HASHES --out-verdict OUT_VERDICT\n"
    "                    [--shard STATS HASHES VERDICT]\n",
    option_specs, sizeof option_specs / sizeof option_specs[0]};

static const char *const world_keys[WORLD_PARTS] = {"world_sha256", "salt_sha256", "run_ms"};

struct merge {
    struct pyaccess access;
    struct json_value *expect;
    struct sim_stats stats;
    struct text *raw;
    struct text *hashes;
    struct text *verdicts;
    struct json_value *failures;
    struct json_value *world[WORLD_PARTS];
    bool one_world;
    struct sim_hashes rows;
    size_t distinct;
    struct json_value *asked;
    struct json_value *ran;
};

static bool read_shard(struct merge *merge, char **paths)
{
    size_t shard = merge->stats.count++;
    for (size_t i = 0; i < SHARD_FILES; i++) {
        if (!file_read(merge->access.arena, paths[i], &merge->raw[shard * SHARD_FILES + i], merge->access.failure)) {
            return false;
        }
    }
    return true;
}

static bool decode_shard(struct merge *merge, size_t shard)
{
    struct arena *arena = merge->access.arena;
    struct failure *failure = merge->access.failure;
    const struct text *raw = &merge->raw[shard * SHARD_FILES];
    struct text stats;
    return pylines_decode(arena, raw[0], &stats, failure) && json_parse_loose(arena, stats, &merge->stats.shards[shard], failure) &&
           pylines_decode(arena, raw[1], &merge->hashes[shard], failure) && pylines_decode(arena, raw[2], &merge->verdicts[shard], failure);
}

static bool read_shards(struct merge *merge, const struct options *options)
{
    size_t count = options_uses(options, OPTION_SHARD);
    merge->stats.shards = arena_allocate(merge->access.arena, (count + 1) * sizeof *merge->stats.shards);
    merge->hashes = arena_allocate(merge->access.arena, (count + 1) * sizeof *merge->hashes);
    merge->verdicts = arena_allocate(merge->access.arena, (count + 1) * sizeof *merge->verdicts);
    merge->raw = arena_allocate(merge->access.arena, (count + 1) * SHARD_FILES * sizeof *merge->raw);
    for (size_t i = 0; i < options->count; i++) {
        if (options->uses[i].option == OPTION_SHARD && !read_shard(merge, options->uses[i].values)) {
            return false;
        }
    }
    return true;
}

static bool note_world(struct merge *merge, const struct json_value *stats, bool is_first)
{
    struct json_value *world[WORLD_PARTS];
    for (size_t i = 0; i < WORLD_PARTS; i++) {
        if (!pyaccess_key(merge->access, stats, world_keys[i], &world[i])) {
            return false;
        }
    }
    for (size_t i = 0; i < WORLD_PARTS; i++) {
        if (!pyvalue_hashable(merge->access, world[i])) {
            return false;
        }
        merge->world[i] = is_first ? world[i] : merge->world[i];
        merge->one_world = merge->one_world && pyvalue_equal(merge->world[i], world[i]);
    }
    return true;
}

static bool add_failures(struct merge *merge, const struct json_value *stats)
{
    struct json_value *failures = NULL;
    const struct json_value *items = NULL;
    if (!pyaccess_key(merge->access, stats, "failures", &failures) || !pyaccess_items(merge->access, failures, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        json_append(merge->access.arena, merge->failures, items->items[i]);
    }
    return true;
}

static bool decode_shards(struct merge *merge)
{
    for (size_t i = 0; i < merge->stats.count; i++) {
        if (!decode_shard(merge, i)) {
            return false;
        }
    }
    return true;
}

static bool collect(struct merge *merge)
{
    merge->failures = json_new(merge->access.arena, JSON_ARRAY);
    merge->one_world = merge->stats.count > 0;
    for (size_t i = 0; i < merge->stats.count; i++) {
        const struct json_value *stats = merge->stats.shards[i];
        if (!add_failures(merge, stats) || !note_world(merge, stats, i == 0) ||
            !sim_hashes_parse(merge->access.arena, merge->hashes[i], &merge->rows, merge->access.failure)) {
            return false;
        }
    }
    sim_hashes_settle(&merge->rows);
    merge->distinct = sim_hashes_distinct_traces(merge->access.arena, &merge->rows);
    return true;
}

static bool sum_of(struct merge *merge, const char *key, struct json_value **total)
{
    struct pynumber_sum sum;
    pynumber_sum_start(merge->access.arena, &sum);
    for (size_t i = 0; i < merge->stats.count; i++) {
        struct json_value *item = NULL;
        if (!pyaccess_key(merge->access, merge->stats.shards[i], key, &item) || !pynumber_sum_add(merge->access, &sum, item)) {
            return false;
        }
    }
    *total = pynumber_sum_finish(merge->access.arena, &sum);
    return true;
}

static size_t span_of(struct text value, bool spaces)
{
    size_t offset = 0;
    size_t length = 0;
    while (offset < value.length && unicode_is_space(utf8_decode(value, offset, &length)) == spaces) {
        offset += length;
    }
    return offset;
}

static struct text next_word(struct text *rest)
{
    struct text words = text_from(*rest, span_of(*rest, true));
    struct text word = text_slice(words, 0, span_of(words, false));
    *rest = text_from(words, word.length);
    return word;
}

static struct text first_rule(const struct merge *merge)
{
    for (size_t i = 0; i < merge->stats.count; i++) {
        struct text rest = merge->verdicts[i];
        if (!text_is(next_word(&rest), "pass")) {
            struct text rule = next_word(&rest);
            return rule.length > 0 ? rule : text_of("sim-crash");
        }
    }
    return text_of("");
}

static enum pynumber_order order_to(struct arena *arena, const struct json_value *number, long long other)
{
    return pynumber_compare(number, json_integer(arena, other));
}

static bool counts_nothing(const struct merge *merge)
{
    const struct json_value *counts[] = {merge->expect, merge->asked, merge->ran};
    for (size_t i = 0; i < sizeof counts / sizeof counts[0]; i++) {
        if (order_to(merge->access.arena, counts[i], 0) == PYNUMBER_EQUAL) {
            return true;
        }
    }
    return false;
}

static struct text rule_of(const struct merge *merge)
{
    struct arena *arena = merge->access.arena;
    struct text rule = first_rule(merge);
    if (counts_nothing(merge)) {
        return text_of("sim-no-seeds");
    }
    if (rule.length > 0) {
        return rule;
    }
    enum pynumber_order ran = pynumber_compare(merge->ran, merge->expect);
    if (pynumber_compare(merge->asked, merge->expect) != PYNUMBER_EQUAL || ran != PYNUMBER_EQUAL || !merge->one_world) {
        return text_of(ran == PYNUMBER_LESS ? "sim-no-seeds" : "sim-world-error");
    }
    bool several = order_to(arena, merge->ran, 2) != PYNUMBER_LESS;
    bool repeats = order_to(arena, merge->ran, (long long)merge->distinct) == PYNUMBER_GREATER;
    return text_of(several && repeats ? "sim-vacuous" : "");
}

static bool sums_print(struct pyaccess access, const struct json_value *stats)
{
    static const char *const keys[] = {"counters", "faults", "invariants", "seeds_run"};
    for (size_t i = 0; i < sizeof keys / sizeof keys[0]; i++) {
        const struct json_value *sums = json_get_literal(stats, keys[i]);
        if (sums != NULL && !pydigits_all_print(access, sums)) {
            return false;
        }
    }
    return true;
}

static bool merged_stats(struct merge *merge, struct text *contents)
{
    struct arena *arena = merge->access.arena;
    if (!sim_sort_failures(merge->access, merge->failures)) {
        return false;
    }
    struct json_value *stats = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, stats, "count", merge->expect);
    json_put_literal(arena, stats, "distinct_hashes", json_integer(arena, (long long)merge->distinct));
    json_put_literal(arena, stats, "failures", merge->failures);
    json_put_literal(arena, stats, "schema", json_literal(arena, "sim-stats/1"));
    json_put_literal(arena, stats, "seeds_run", merge->ran);
    json_put_literal(arena, stats, "shards", json_integer(arena, (long long)merge->stats.count));
    if (!sim_extras_merge(merge->access, &merge->stats, stats)) {
        return false;
    }
    for (size_t i = 0; merge->one_world && i < WORLD_PARTS; i++) {
        json_put_literal(arena, stats, world_keys[i], merge->world[i]);
    }
    return sums_print(merge->access, stats) && json_canonical_bytes(arena, stats, contents, NULL);
}

static struct text merged_verdict(const struct merge *merge, struct text rule)
{
    struct buffer out;
    buffer_start(&out, merge->access.arena);
    buffer_add_string(&out, rule.length == 0 ? "pass" : "fail ");
    buffer_add_text(&out, rule);
    buffer_add_byte(&out, '\n');
    return buffer_text(&out);
}

static bool write_output(const struct merge *merge, const struct options *options, enum option_index option, struct text contents)
{
    return output_file_write(merge->access.arena, options_last(options, option), contents, merge->access.failure);
}

struct merged {
    struct text stats;
    struct text hashes;
    struct text verdict;
};

static bool merge_shards(struct merge *merge, struct merged *merged)
{
    if (!decode_shards(merge) || !collect(merge) || !sum_of(merge, "seeds_run", &merge->ran) || !sum_of(merge, "count", &merge->asked)) {
        return false;
    }
    merged->verdict = merged_verdict(merge, rule_of(merge));
    merged->hashes = sim_hashes_text(merge->access.arena, &merge->rows);
    return merged_stats(merge, &merged->stats);
}

static void refused_merge(struct merge *merge, struct merged *merged)
{
    struct arena *arena = merge->access.arena;
    struct json_value *stats = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, stats, "count", merge->expect);
    json_put_literal(arena, stats, "distinct_hashes", json_integer(arena, 0));
    json_put_literal(arena, stats, "failures", json_new(arena, JSON_ARRAY));
    json_put_literal(arena, stats, "schema", json_literal(arena, "sim-stats/1"));
    json_put_literal(arena, stats, "seeds_run", json_integer(arena, 0));
    json_put_literal(arena, stats, "shards", json_integer(arena, (long long)merge->stats.count));
    json_canonical_bytes(arena, stats, &merged->stats, NULL);
    merged->hashes = text_of("");
    merged->verdict = text_of("fail sim-world-error\n");
}

static void write_merged(struct merge *merge, const struct options *options)
{
    struct failure *failure = merge->access.failure;
    struct failure problem;
    struct merged merged;
    failure_clear(&problem);
    if (!read_shards(merge, options)) {
        return;
    }
    merge->access.failure = &problem;
    if (!merge_shards(merge, &merged)) {
        report_failure(merge->access.arena, parser.program, &problem);
        refused_merge(merge, &merged);
    }
    merge->access.failure = failure;
    if (write_output(merge, options, OPTION_OUT_STATS, merged.stats) && write_output(merge, options, OPTION_OUT_HASHES, merged.hashes)) {
        write_output(merge, options, OPTION_OUT_VERDICT, merged.verdict);
    }
}

int sim_merge_run(struct arena *arena, struct arguments arguments)
{
    if (arguments.count > 0 && strcmp(arguments.items[0], "compare") == 0) {
        return sim_compare_run(arena, (struct arguments){arguments.items + 1, arguments.count - 1});
    }
    struct options options = {.arena = arena};
    enum options_outcome outcome = options_parse(&parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return outcome == OPTIONS_HELP ? TOOL_DONE : TOOL_USAGE;
    }
    struct failure failure;
    failure_clear(&failure);
    struct merge merge = {.access = {arena, &failure}, .expect = options.integer};
    write_merged(&merge, &options);
    return report_failure(arena, parser.program, &failure);
}
