#include "decoupling_judge.h"

#include "decoupling_run.h"
#include "file_io.h"
#include "judge_optional.h"
#include "layout_text.h"
#include "sha256.h"

#include <string.h>

enum { CONFIG_FRAMES = 2, BASELINE_FRAMES = 2 };

const char *const decoupling_levels[LEVEL_COUNT] = {"unit", "integration", "simulation", "unleveled"};

struct head_files {
    struct judge_context *context;
    const char *tree;
};

static bool read_head(void *state, struct text path, struct text *bytes)
{
    const struct head_files *head = state;
    struct arena *arena = head->context->arena;
    return layout_read(arena, layout_join(arena, text_of(head->tree), path), bytes, head->context->failure);
}

static bool load_config(struct decoupling_run *run, const char *path)
{
    struct judge_context *context = run->context;
    struct decoupling_files files = {path, judge_optional_path(context, "architecture"), CONFIG_FRAMES};
    return decoupling_config_load(context->arena, &files, &run->config, context->failure);
}

static bool load_head(struct decoupling_run *run)
{
    struct judge_context *context = run->context;
    struct pyaccess access = judge_access(context);
    struct head_files *head = arena_allocate(context->arena, sizeof *head);
    struct decoupling_tree tree = {{NULL, 0}, read_head, head, context->failure, 0, false};
    const char *path = NULL;
    struct json_value *plan = NULL;
    struct json_value *paths = NULL;
    head->context = context;
    return judge_path(context, "tree", &head->tree) && judge_path(context, "plan", &path) && judge_read_json(context, path, &plan) &&
           pyaccess_key(access, plan, "product_paths", &paths) && decoupling_paths(access, paths, &tree.paths) &&
           decoupling_model_load(context->arena, &tree, &run->head);
}

static void find_traits(struct decoupling_run *run)
{
    const struct decoupling_config *config = &run->config;
    run->traits = arena_allocate(run->context->arena, run->head.count + 1);
    for (size_t i = 0; i < run->head.count; i++) {
        const struct decoupling_target *target = &run->head.targets[i];
        bool library = decoupling_is_library(target) && !decoupling_is_in(config, DECOUPLING_FAKE, target->label);
        bool composition = decoupling_is_in(config, DECOUPLING_COMPOSITION, target->label);
        bool restricted = composition || decoupling_is_in(config, DECOUPLING_COMPONENT, target->label);
        unsigned traits = library || text_is(target->kind, "c_binary") ? TRAIT_MODULE : 0;
        traits |= composition ? TRAIT_COMPOSITION : 0;
        traits |= restricted ? TRAIT_RESTRICTED : 0;
        traits |= decoupling_is_in(config, DECOUPLING_CONTRACT, target->label) ? TRAIT_CONTRACT : 0;
        run->traits[i] = (unsigned char)traits;
    }
}

static bool judge_rules(struct decoupling_run *run)
{
    for (size_t i = 0; i < DECOUPLING_RULE_COUNT; i++) {
        buffer_start(&run->violations[i], run->context->arena);
    }
    if (!decoupling_require_facts(run)) {
        return false;
    }
    find_traits(run);
    if (!decoupling_judge_deps(run)) {
        return false;
    }
    decoupling_judge_tests(run);
    decoupling_judge_contracts(run);
    return decoupling_judge_baseline(run, judge_optional_path(run->context, "baseline"), BASELINE_FRAMES);
}

static bool put_sha(struct judge_context *context, struct json_value *finding, const char *key, const char *path)
{
    struct text bytes;
    if (path != NULL && !file_read(context->arena, path, &bytes, context->failure)) {
        return false;
    }
    json_put_literal(context->arena, finding, key,
                     path == NULL ? json_new(context->arena, JSON_NULL) : json_string(context->arena, sha256_text(context->arena, bytes)));
    return true;
}

static bool inputs_finding(struct judge_context *context)
{
    struct json_value *finding = judge_finding(context, "decoupling-inputs", SEVERITY_INFO);
    return put_sha(context, finding, "config_sha256", judge_optional_path(context, "config")) &&
           put_sha(context, finding, "baseline_sha256", judge_optional_path(context, "baseline"));
}

static void put_number(struct arena *arena, struct json_value *object, const char *key, size_t number)
{
    json_put_literal(arena, object, key, json_integer(arena, (long long)number));
}

static size_t *relinked(struct decoupling_run *run)
{
    size_t *counts = arena_allocate(run->context->arena, (2 * run->head.count + 1) * sizeof *counts);
    memset(counts, 0, (2 * run->head.count + 1) * sizeof *counts);
    for (size_t i = 0; i < run->head.count; i++) {
        size_t test = text_is(run->head.targets[i].kind, "c_test") ? 1 : 0;
        const size_t *reached = NULL;
        size_t count = decoupling_closure(&run->head, i, &reached);
        for (size_t j = 0; j < count; j++) {
            counts[2 * reached[j] + test]++;
        }
    }
    return counts;
}

static struct json_value *count_pair(struct arena *arena, const size_t *counts)
{
    struct json_value *pair = json_new(arena, JSON_ARRAY);
    json_append(arena, pair, json_integer(arena, (long long)counts[0]));
    json_append(arena, pair, json_integer(arena, (long long)counts[1]));
    return pair;
}

static struct json_value *fan_out(struct decoupling_run *run)
{
    struct arena *arena = run->context->arena;
    struct json_value *summary = json_new(arena, JSON_OBJECT);
    struct json_value *modules = json_new(arena, JSON_OBJECT);
    const size_t *counts = relinked(run);
    size_t most = 0;
    size_t sum = 0;
    for (size_t i = 0; i < run->head.count; i++) {
        if (!decoupling_is_library(&run->head.targets[i])) {
            continue;
        }
        json_put(arena, modules, run->head.targets[i].label, count_pair(arena, &counts[2 * i]));
        most = counts[2 * i + 1] > most ? counts[2 * i + 1] : most;
        sum += counts[2 * i + 1];
    }
    put_number(arena, summary, "modules", modules->count);
    put_number(arena, summary, "tests_relinked_max", most);
    put_number(arena, summary, "tests_relinked_sum", sum);
    json_put_literal(arena, summary, "per_module", modules);
    return summary;
}

static void put_metadata(struct decoupling_run *run, struct json_value *frozen)
{
    struct arena *arena = run->context->arena;
    struct json_value *metadata = run->context->result->metadata;
    struct json_value *tests = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < LEVEL_COUNT; i++) {
        put_number(arena, tests, decoupling_levels[i], run->levels[i]);
    }
    json_put_literal(arena, metadata, "tests", tests);
    json_put_literal(arena, metadata, "frozen", frozen);
    put_number(arena, metadata, "targets", run->head.count);
    json_put_literal(arena, metadata, "fan_out", fan_out(run));
}

bool decoupling_judge(struct judge_context *context)
{
    struct decoupling_run *run = arena_allocate(context->arena, sizeof *run);
    struct json_value *frozen = json_new(context->arena, JSON_ARRAY);
    const char *config = judge_optional_path(context, "config");
    const char *facts = NULL;
    memset(run, 0, sizeof *run);
    run->context = context;
    if (config == NULL) {
        judge_finding(context, "not-applicable", SEVERITY_INFO);
        return true;
    }
    if (!load_config(run, config) || !judge_path(context, "facts", &facts) ||
        !facts_load_directory(context->arena, facts, &run->facts, context->failure) || !load_head(run) || !judge_rules(run) ||
        !decoupling_judge_interfaces(run, frozen) || !inputs_finding(context)) {
        return false;
    }
    put_metadata(run, frozen);
    return true;
}
