#include "suppressions_judge.h"

#include "approval_names.h"
#include "layout_text.h"
#include "product_layout.h"
#include "repo_path.h"
#include "suppressions.h"
#include "utf8.h"

#include <string.h>

struct text suppressions_seen_key(struct arena *arena, const struct violation *violation)
{
    struct buffer key;
    buffer_start(&key, arena);
    buffer_add_text(&key, violation->shown);
    buffer_add_byte(&key, '\0');
    buffer_add_signed(&key, violation->line);
    buffer_add_byte(&key, '\0');
    buffer_add_string(&key, patterns_id(violation->pattern));
    return buffer_text(&key);
}

static struct text violation_scope(struct arena *arena, const struct violation *violation)
{
    struct buffer scope;
    buffer_start(&scope, arena);
    buffer_add_text(&scope, violation->shown);
    buffer_add_byte(&scope, ':');
    buffer_add_signed(&scope, violation->line);
    buffer_add_byte(&scope, '-');
    buffer_add_string(&scope, patterns_id(violation->pattern));
    buffer_add(&scope, "", 0);
    return buffer_text(&scope);
}

static bool use_approval(struct suppressions *state, const struct approval *approval)
{
    if (state->used.count == state->used_capacity) {
        struct approval_stems grown;
        state->used_capacity = state->used_capacity == 0 ? 16 : state->used_capacity * 2;
        approvals_stems_start(state->context->arena, &grown, state->used_capacity);
        for (size_t i = 0; i < state->used.count; i++) {
            grown.items[i] = state->used.items[i];
        }
        grown.count = state->used.count;
        state->used = grown;
    }
    return approvals_use(state->context, &state->used, approval);
}

bool suppressions_violation(struct suppressions *state, const struct violation *violation, const char *rule)
{
    struct arena *arena = state->context->arena;
    if (strcmp(rule, "forbidden-pattern") == 0) {
        struct text key = suppressions_seen_key(arena, violation);
        buffer_add(&state->seen, (const char *)&key, sizeof key);
    }
    const struct approval *approval = approvals_covering(&state->approvals, "suppression", violation_scope(arena, violation));
    if (approval != NULL) {
        return use_approval(state, approval);
    }
    struct json_value *finding = judge_finding(state->context, rule, SEVERITY_ERROR);
    json_put_literal(arena, finding, "path", json_string(arena, violation->shown));
    json_put_literal(arena, finding, "line", json_integer(arena, violation->line));
    json_put_literal(arena, finding, "pattern", json_literal(arena, patterns_id(violation->pattern)));
    return true;
}

static bool tree_line(struct suppressions *state, const struct pattern_line *line, struct text shown, long long number)
{
    patterns_matching(state->context->arena, &state->patterns, line, state->hits);
    for (size_t i = 0; i < state->patterns.count; i++) {
        struct violation violation = {shown, number, i};
        if (!state->hits[i] || text_set_has(&state->seen_set, suppressions_seen_key(state->context->arena, &violation))) {
            continue;
        }
        if (!suppressions_violation(state, &violation, "forbidden-pattern-in-tree")) {
            return false;
        }
    }
    return true;
}

static bool tree_lines(struct suppressions *state, struct text data, struct pattern_line *line, struct text shown)
{
    size_t start = 0;
    long long number = 1;
    for (size_t i = 0; i <= data.length; i++) {
        if (i < data.length && data.bytes[i] != '\n') {
            continue;
        }
        line->above = line->line;
        line->line = patterns_latin1(state->context->arena, (struct text){data.bytes + start, i - start});
        if (!tree_line(state, line, shown, number++)) {
            return false;
        }
        start = i + 1;
    }
    return true;
}

static bool tree_file(struct suppressions *state, const struct git_tree_entry *entry)
{
    struct arena *arena = state->context->arena;
    struct text shown = repo_path_display(arena, entry->path);
    struct text data;
    if (!gitfacts_blob(judge_access(state->context), &state->facts, entry->blob, &data)) {
        return false;
    }
    struct pattern_line line = {layout_escaped(arena, entry->path), text_of(""), text_of("")};
    return tree_lines(state, data, &line, shown);
}

static bool is_copied(struct arena *arena, const struct product_config *config, const struct layout_globs *always,
                      const struct git_tree_entry *entry)
{
    struct utf8_problem problem;
    if (utf8_find_problem(entry->path, &problem) || repo_path_unsafe_reason(entry->path) != NULL) {
        return false;
    }
    bool plain = json_is_string(entry->mode, "100644") || json_is_string(entry->mode, "100755");
    return layout_copies(arena, config, always, entry->path) && plain;
}

static bool scan_tree(struct suppressions *state, const struct product_config *config)
{
    struct arena *arena = state->context->arena;
    struct layout_globs always = layout_always(arena);
    for (size_t i = 0; i < state->facts.tree_count; i++) {
        const struct git_tree_entry *entry = &state->facts.tree[i];
        if (is_copied(arena, config, &always, entry) && !tree_file(state, entry)) {
            return false;
        }
    }
    return true;
}

static bool scan_changes(struct suppressions *state)
{
    struct judge_context *context = state->context;
    for (size_t i = 0; i < state->approvals.problems->count; i++) {
        json_append(context->arena, context->result->findings, state->approvals.problems->items[i]);
    }
    for (size_t i = 0; i < state->facts.changed_count; i++) {
        if (!suppressions_change(state, &state->facts.changed[i])) {
            return false;
        }
    }
    const struct text *keys = (const struct text *)(const void *)state->seen.bytes;
    text_set_build(context->arena, keys, state->seen.length / sizeof *keys, &state->seen_set);
    return true;
}

static bool put_metadata(struct suppressions *state)
{
    struct arena *arena = state->context->arena;
    struct json_value *metadata = state->context->result->metadata;
    struct json_value *used = NULL;
    if (!approvals_sorted_stems(state->context, &state->used, &used)) {
        return false;
    }
    json_put_literal(arena, metadata, "merge_base", json_get_literal(state->facts.document, "merge_base"));
    json_put_literal(arena, metadata, "head", json_get_literal(state->facts.document, "head"));
    json_put_literal(arena, metadata, "approvals_used", used);
    return true;
}

bool suppressions_decide(struct judge_context *context, const struct gitfacts *facts, const struct approval_set *approvals,
                         const struct product_config *product)
{
    struct suppressions *state = arena_allocate(context->arena, sizeof *state);
    memset(state, 0, sizeof *state);
    state->context = context;
    state->facts = *facts;
    state->approvals = *approvals;
    patterns_compile(context->arena, &state->patterns);
    state->hits = arena_allocate(context->arena, state->patterns.count * sizeof *state->hits);
    buffer_start(&state->seen, context->arena);
    if (!scan_changes(state) || (product != NULL && !scan_tree(state, product))) {
        return false;
    }
    approval_names_findings(context, state->facts.tree, state->facts.tree_count);
    return put_metadata(state);
}

bool suppressions_judge(struct judge_context *context)
{
    struct gitfacts facts;
    struct product_config product;
    struct approval_set approvals;
    const char *paths[3];
    return judge_path(context, "gitfacts", &paths[0]) && gitfacts_load(context->arena, paths[0], &facts, context->failure) &&
           judge_path(context, "product", &paths[1]) && product_load(context, paths[1], &product) &&
           judge_path(context, "approvals", &paths[2]) && approvals_load_resolved(context, paths[2], &approvals) &&
           suppressions_decide(context, &facts, &approvals, &product);
}
