#include "sim.h"

#include "buffer.h"
#include "pyint.h"

enum { IDENTITY_SEEDS = 10, SMALL_DIGITS = 18 };

static struct text *failed_indexes(struct arena *arena, const struct json_value *failures)
{
    struct text *indexes = arena_allocate(arena, (failures->count + 1) * sizeof *indexes);
    for (size_t i = 0; i < failures->count; i++) {
        indexes[i] = pyint_digits(arena, json_get_literal(failures->items[i], "index"));
    }
    return indexes;
}

static bool check_disjoint(struct sim_run *run, const struct sim_result *result, const struct text *failed)
{
    struct text_set distinct;
    bool disjoint = text_set_build(run->context->arena, failed, result->failures->count, &distinct);
    for (size_t i = 0; disjoint && i < distinct.count; i++) {
        disjoint = sim_row_find(&result->rows, distinct.items[i]) == NULL;
    }
    return disjoint || sim_fail(run->context, sim_name(result->label), sim_word("a seed is both finished and failed, or failed twice"));
}

static unsigned long long small_number(struct text digits)
{
    unsigned long long number = 0;
    for (size_t i = 0; i < digits.length; i++) {
        number = number * 10 + (unsigned long long)(digits.bytes[i] - '0');
    }
    return number;
}

static bool number_below(struct text digits, size_t limit)
{
    return digits.length <= SMALL_DIGITS && small_number(digits) < limit;
}

static struct text one_less(struct arena *arena, const struct json_value *natural)
{
    if (natural->digits.length == 0) {
        return pyint_digits(arena, json_integer(arena, natural->integer - 1));
    }
    return pyint_subtract(arena, natural->digits, text_of("1"));
}

static bool check_range(struct sim_run *run, const struct sim_result *result, const struct text *failed)
{
    const struct json_value *seeds_run = json_get_literal(result->stats, "seeds_run");
    size_t total = result->failures->count + result->rows.count;
    bool exact = seeds_run->digits.length == 0 && (unsigned long long)seeds_run->integer == total;
    for (size_t i = 0; exact && i < result->failures->count; i++) {
        exact = number_below(failed[i], total);
    }
    for (size_t i = 0; exact && i < result->rows.count; i++) {
        exact = number_below(result->rows.items[i].index, total);
    }
    struct sim_words why = {"the hashes and failure rows do not name exactly the seeds 0..", one_less(run->context->arena, seeds_run), ""};
    return exact || sim_fail(run->context, sim_name(result->label), why);
}

static bool wrong_seed(struct sim_run *run, const struct sim_result *result, const char *before, struct text index)
{
    struct sim_words why = {before, index, " is not the one the salt and the world give"};
    return sim_fail(run->context, sim_name(result->label), why);
}

bool sim_check_seeds(struct sim_run *run, const struct sim_result *result, const unsigned char *world)
{
    struct arena *arena = run->context->arena;
    const struct text *failed = failed_indexes(arena, result->failures);
    if (!check_disjoint(run, result, failed) || !check_range(run, result, failed)) {
        return false;
    }
    for (size_t i = 0; i < result->rows.count; i++) {
        const struct sim_row *row = &result->rows.items[i];
        if (!text_equal(row->seed, sim_seed(arena, &run->salt, world, small_number(row->index)))) {
            return wrong_seed(run, result, "seed ", row->index);
        }
    }
    for (size_t i = 0; i < result->failures->count; i++) {
        const struct json_value *seed = json_get_literal(result->failures->items[i], "seed");
        if (seed->kind != JSON_STRING || !text_equal(seed->string, sim_seed(arena, &run->salt, world, small_number(failed[i])))) {
            return wrong_seed(run, result, "failed seed ", failed[i]);
        }
    }
    return true;
}

static size_t distinct_traces(struct arena *arena, const struct sim_rows *rows)
{
    struct text *traces = arena_allocate(arena, (rows->count + 1) * sizeof *traces);
    struct text_set distinct;
    for (size_t i = 0; i < rows->count; i++) {
        traces[i] = rows->items[i].trace;
    }
    text_set_build(arena, traces, rows->count, &distinct);
    return distinct.count;
}

static void count_findings(struct sim_run *run, const struct sim_result *result)
{
    struct arena *arena = run->context->arena;
    struct json_value *count = json_get_literal(result->stats, "count");
    struct json_value *seeds_run = json_get_literal(result->stats, "seeds_run");
    long long required = run->policy.seeds[run->tier];
    if (json_natural_below(count, required) || json_integer_compare(count, seeds_run) != 0) {
        struct json_value *finding = judge_target_finding(run->context, "sim-seeds-short", result->label);
        json_put_literal(arena, finding, "required", json_integer(arena, required));
        json_put_literal(arena, finding, "count", count);
        json_put_literal(arena, finding, "seeds_run", seeds_run);
    }
}

static bool wrong_distinct(struct sim_run *run, const struct sim_result *result, size_t distinct)
{
    struct buffer why;
    buffer_start(&why, run->context->arena);
    buffer_add_string(&why, "distinct_hashes says ");
    buffer_add_text(&why, pyint_digits(run->context->arena, json_get_literal(result->stats, "distinct_hashes")));
    buffer_add_string(&why, ", the hashes file has ");
    buffer_add_unsigned(&why, distinct);
    return sim_fail(run->context, sim_name(result->label), sim_name(buffer_text(&why)));
}

bool sim_seed_findings(struct sim_run *run, const struct sim_result *result)
{
    struct arena *arena = run->context->arena;
    count_findings(run, result);
    size_t distinct = distinct_traces(arena, &result->rows);
    if (result->failures->count == 0 && !json_number_equals(json_get_literal(result->stats, "distinct_hashes"), (long long)distinct)) {
        return wrong_distinct(run, result, distinct);
    }
    if (result->rows.count >= 2 && distinct < result->rows.count) {
        struct json_value *finding = judge_target_finding(run->context, "sim-vacuous", result->label);
        json_put_literal(arena, finding, "what", json_literal(arena, "seeds"));
        json_put_literal(arena, finding, "seeds", json_integer(arena, (long long)result->rows.count));
        json_put_literal(arena, finding, "distinct", json_integer(arena, (long long)distinct));
    }
    return true;
}

static bool rows_equal(const struct sim_row *san, const struct sim_row *release)
{
    return text_equal(san->seed, release->seed) && text_equal(san->trace, release->trace) && text_equal(san->state, release->state);
}

void sim_mode_findings(struct sim_run *run, const struct sim_result *result)
{
    struct arena *arena = run->context->arena;
    size_t total = result->failures->count + result->rows.count;
    for (size_t i = 0; i < IDENTITY_SEEDS && i < total; i++) {
        struct text index = pyint_digits(arena, json_integer(arena, (long long)i));
        const struct sim_row *san = sim_row_find(&result->rows, index);
        const struct sim_row *release = sim_row_find(&result->release, index);
        if (san == NULL || (release != NULL && rows_equal(san, release))) {
            continue;
        }
        struct json_value *finding = judge_target_finding(run->context, "sim-nondeterministic", result->label);
        const char *why = release != NULL ? "release and san differ" : "missing in the release run";
        json_put_literal(arena, finding, "index", json_integer(arena, (long long)i));
        json_put_literal(arena, finding, "why", json_literal(arena, why));
    }
}
