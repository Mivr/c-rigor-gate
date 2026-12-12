#include "mutants_findings.h"

#include "buffer.h"
#include "pyrepr.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { MAX_UNVIABLE_PERCENT = 25, MIN_KILLS = 4, RATIO_SPACE = 32 };

static const char *const verdict_names[] = {"killed-assert", "killed-crash", "killed-perf", "survived",
                                            "equivalent",    "duplicate",    "unviable",    "unrun"};

const char *mutant_verdict_name(enum verdict_kind kind)
{
    return verdict_names[kind];
}

static void put_count(struct module_run *run, struct json_value *object, const char *key, size_t count)
{
    json_put_literal(run->context->arena, object, key, json_integer(run->context->arena, (long long)count));
}

static size_t count_kind(const struct module_run *run, enum verdict_kind kind)
{
    size_t count = 0;
    for (size_t i = 0; i < run->report->mutant_count; i++) {
        count += run->verdicts[i].kind == kind ? 1 : 0;
    }
    return count;
}

static bool blind_sources(struct module_run *run)
{
    const struct mutant_report *report = run->report;
    bool found = false;
    for (size_t i = 0; i < report->source_count; i++) {
        const struct mutant_source *source = &report->sources[i];
        size_t place = (size_t)json_get(report->places, source->file)->integer;
        if (source->function_count > 0 && run->functions.by_source[place].count == 0) {
            put_count(run, module_file_finding(run, "no-mutants", source->file), "functions", source->function_count);
            found = true;
        }
    }
    return found;
}

void module_blindness(struct module_run *run)
{
    size_t total = run->report->mutant_count;
    size_t unviable = count_kind(run, VERDICT_UNVIABLE);
    bool blind = blind_sources(run);
    if (total == 0 && !blind) {
        put_count(run, module_file_finding(run, "no-mutants", text_of("*")), "functions", 0);
    }
    if (total > 0 && unviable == total) {
        put_count(run, module_finding(run, "all-unviable"), "mutants", total);
    } else if (unviable * 100 > MAX_UNVIABLE_PERCENT * total) {
        struct json_value *finding = module_finding(run, "unviable-ratio");
        put_count(run, finding, "unviable", unviable);
        put_count(run, finding, "total", total);
    }
}

void module_hidden(struct module_run *run)
{
    static const char *const keys[] = {"line", "function", "macro", "defined_in"};
    for (size_t i = 0; i < run->report->source_count; i++) {
        const struct mutant_source *source = &run->report->sources[i];
        for (size_t j = 0; j < source->hidden->count; j++) {
            struct json_value *finding = module_file_finding(run, "macro-hidden-code", source->file);
            for (size_t key = 0; key < sizeof keys / sizeof keys[0]; key++) {
                json_put_literal(run->context->arena, finding, keys[key], json_get_literal(source->hidden->items[j], keys[key]));
            }
        }
    }
}

struct named_verdict {
    struct text ident;
    size_t index;
};

static int compare_named(const void *left, const void *right)
{
    const struct named_verdict *first = left;
    const struct named_verdict *second = right;
    int order = text_compare(first->ident, second->ident);
    return order != 0 ? order : (first->index > second->index) - (first->index < second->index);
}

static struct named_verdict *named_verdicts(const struct module_run *run)
{
    size_t count = run->report->mutant_count;
    struct named_verdict *named = arena_allocate(run->context->arena, (count + 1) * sizeof *named);
    for (size_t i = 0; i < count; i++) {
        named[i] = (struct named_verdict){run->report->mutants[i].ident, i};
    }
    qsort(named, count, sizeof *named, compare_named);
    return named;
}

static enum verdict_kind kind_by_id(const struct module_run *run, const struct named_verdict *named, struct text ident)
{
    size_t low = 0;
    size_t high = run->report->mutant_count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (text_compare(named[middle].ident, ident) <= 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return run->verdicts[named[low - 1].index].kind;
}

struct function_counts {
    size_t kinds[VERDICT_COUNT];
};

static struct function_counts *count_functions(const struct module_run *run)
{
    size_t size = (run->functions.count + 1) * sizeof(struct function_counts);
    struct function_counts *counts = arena_allocate(run->context->arena, size);
    const struct named_verdict *named = named_verdicts(run);
    memset(counts, 0, size);
    for (size_t i = 0; i < run->report->mutant_count; i++) {
        const struct mutant *original = run->verdicts[i].original;
        enum verdict_kind kind = original != NULL ? kind_by_id(run, named, original->ident) : run->verdicts[i].kind;
        counts[run->functions.of_mutant[i]].kinds[kind]++;
    }
    return counts;
}

static struct json_value *function_finding(struct module_run *run, const char *rule, const struct mutated_function *function)
{
    struct json_value *finding = module_file_finding(run, rule, run->report->sources[function->source].file);
    json_put_literal(run->context->arena, finding, "function", json_string(run->context->arena, function->name));
    return finding;
}

static void crash_ratio(struct module_run *run, const struct mutated_function *function, const struct function_counts *counts)
{
    struct arena *arena = run->context->arena;
    size_t asserts = counts->kinds[VERDICT_KILLED_ASSERT];
    size_t crashes = counts->kinds[VERDICT_KILLED_CRASH];
    if (asserts == 0 || asserts + crashes < MIN_KILLS || crashes * 2 <= asserts + crashes) {
        return;
    }
    struct json_value *finding = function_finding(run, "crash-kill-ratio", function);
    char *ratio = arena_allocate(arena, RATIO_SPACE);
    snprintf(ratio, RATIO_SPACE, "%.3f", (double)crashes / (double)(asserts + crashes));
    put_count(run, finding, "asserts", asserts);
    put_count(run, finding, "crashes", crashes);
    put_count(run, finding, "min_kills", MIN_KILLS);
    json_put_literal(arena, finding, "ratio", json_literal(arena, ratio));
    json_put_literal(arena, finding, "threshold", json_literal(arena, "1/2"));
}

void module_function_kinds(struct module_run *run)
{
    const struct function_counts *counts = count_functions(run);
    for (size_t i = 0; i < run->functions.count; i++) {
        const size_t *kinds = counts[i].kinds;
        bool judged = kinds[VERDICT_KILLED_ASSERT] + kinds[VERDICT_KILLED_PERF] + kinds[VERDICT_SURVIVED] + kinds[VERDICT_UNRUN] > 0;
        if (!judged) {
            const char *rule = kinds[VERDICT_KILLED_CRASH] > 0 ? "crash-only-function" : "no-assert-kill-function";
            function_finding(run, rule, &run->functions.items[i]);
        }
        crash_ratio(run, &run->functions.items[i], &counts[i]);
    }
}

struct text mutant_place(struct arena *arena, const struct mutant *mutant)
{
    struct buffer place;
    buffer_start(&place, arena);
    buffer_add_text(&place, mutant->file);
    buffer_add_byte(&place, ':');
    pystr_value(&place, json_get_literal(mutant->document, "line"));
    return buffer_text(&place);
}

static struct json_value *survivors(struct module_run *run)
{
    struct arena *arena = run->context->arena;
    struct json_value *list = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < run->report->mutant_count; i++) {
        const struct mutant *mutant = &run->report->mutants[i];
        if (run->verdicts[i].kind == VERDICT_SURVIVED) {
            struct json_value *item = json_new(arena, JSON_OBJECT);
            json_put_literal(arena, item, "id", json_string(arena, mutant->ident));
            json_put_literal(arena, item, "at", json_string(arena, mutant_place(arena, mutant)));
            json_put_literal(arena, item, "operator", json_get_literal(mutant->document, "operator"));
            json_put_literal(arena, item, "replacement", json_get_literal(mutant->document, "replacement"));
            json_append(arena, list, item);
        }
    }
    return list;
}

static struct json_value *operator_counts(const struct module_run *run)
{
    struct arena *arena = run->context->arena;
    struct json_value *counts = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < run->report->mutant_count; i++) {
        struct text name = json_get_literal(run->report->mutants[i].document, "operator")->string;
        struct json_value *count = json_get(counts, name);
        if (count == NULL) {
            count = json_integer(arena, 0);
            json_put(arena, counts, name, count);
        }
        count->integer++;
    }
    return counts;
}

static struct json_value *folded_counts(struct module_run *run)
{
    size_t folded = 0;
    size_t equivalent = 0;
    for (size_t i = 0; i < run->report->mutant_count; i++) {
        const struct mutant *mutant = &run->report->mutants[i];
        if (mutant->object.compiled && text_equal(mutant->object.hash, run->report->sources[mutant->source].baseline.hash)) {
            folded++;
            equivalent += run->verdicts[i].kind == VERDICT_EQUIVALENT ? 1 : 0;
        }
    }
    struct json_value *counts = json_new(run->context->arena, JSON_OBJECT);
    put_count(run, counts, "equivalent_o2", folded);
    put_count(run, counts, "equivalent_o0", equivalent);
    return counts;
}

static void put_header_constants(struct module_run *run, struct json_value *summary)
{
    const struct json_value *constants = run->report->header_constants;
    size_t objects = 0;
    if (constants == NULL) {
        return;
    }
    for (size_t i = 0; i < constants->count; i++) {
        const struct json_value *count = json_get_literal(constants->items[i], "k");
        objects += count != NULL && count->kind == JSON_INTEGER && count->integer > 0 ? (size_t)count->integer : 0;
    }
    struct json_value *header = json_new(run->context->arena, JSON_OBJECT);
    put_count(run, header, "constants", constants->count);
    put_count(run, header, "recompiles", objects);
    json_put_literal(run->context->arena, summary, "header_constants", header);
}

struct json_value *module_summary(struct module_run *run, struct json_value *perf)
{
    struct arena *arena = run->context->arena;
    struct json_value *summary = json_new(arena, JSON_OBJECT);
    struct json_value *verdicts = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < VERDICT_COUNT; i++) {
        put_count(run, verdicts, verdict_names[i], count_kind(run, (enum verdict_kind)i));
    }
    put_count(run, summary, "total", run->report->mutant_count);
    json_put_literal(arena, summary, "verdicts", verdicts);
    json_put_literal(arena, summary, "operators", operator_counts(run));
    json_put_literal(arena, summary, "survivors", survivors(run));
    json_put_literal(arena, summary, "tce", folded_counts(run));
    put_header_constants(run, summary);
    if (perf != NULL) {
        json_put_literal(arena, summary, "perf", perf);
    }
    return summary;
}
