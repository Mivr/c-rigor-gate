#include "product_layout.h"

#include "buffer.h"
#include "layout_text.h"
#include "repo_path.h"
#include "text_set.h"

#include <stdlib.h>
#include <string.h>

struct coverage {
    struct judge_context *context;
    const struct product_config *config;
    const struct layout_entries *entries;
    struct layout_globs always;
    struct path_parts *parts;
    struct text_set named;
};

struct lowered {
    struct text lower;
    size_t index;
};

static void add_finding(struct judge_context *context, const char *rule, struct text path, const char *reason)
{
    struct json_value *finding = judge_finding(context, rule, SEVERITY_ERROR);
    json_put_literal(context->arena, finding, "path", json_string(context->arena, path));
    json_put_literal(context->arena, finding, "reason", json_literal(context->arena, reason));
}

static struct text joined_path(struct arena *arena, struct text directory, struct text value)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_text(&out, directory);
    if (directory.length > 0 && directory.bytes[directory.length - 1] != '/') {
        buffer_add_byte(&out, '/');
    }
    buffer_add_text(&out, value);
    buffer_add(&out, "", 0);
    return layout_normpath(arena, buffer_text(&out));
}

static void name_value(struct coverage *coverage, struct buffer *named, struct text directory, struct text value)
{
    if (value.length == 0 || memchr(value.bytes, ':', value.length) != NULL || value.bytes[0] == '/') {
        return;
    }
    struct text joined = joined_path(coverage->context->arena, directory, value);
    buffer_add(named, (const char *)&joined, sizeof joined);
}

static size_t quoted_end(struct text text, size_t start)
{
    char quote = text.bytes[start];
    size_t end = start + 1;
    while (end < text.length && text.bytes[end] != quote && text.bytes[end] != '\\' && text.bytes[end] != '\n') {
        end++;
    }
    return end < text.length && text.bytes[end] == quote ? end : 0;
}

static void name_buck(struct coverage *coverage, struct buffer *named, const struct layout_buck *buck)
{
    struct text directory = layout_dirname(buck->path);
    size_t offset = 0;
    while (offset < buck->text.length) {
        char quote = buck->text.bytes[offset];
        size_t end = quote == '"' || quote == '\'' ? quoted_end(buck->text, offset) : 0;
        if (end == 0) {
            offset++;
            continue;
        }
        name_value(coverage, named, directory, (struct text){buck->text.bytes + offset + 1, end - offset - 1});
        offset = end + 1;
    }
}

static void named_files(struct coverage *coverage, const struct layout_bucks *bucks)
{
    struct arena *arena = coverage->context->arena;
    struct buffer named;
    buffer_start(&named, arena);
    for (size_t i = 0; i < bucks->count; i++) {
        name_buck(coverage, &named, &bucks->items[i]);
    }
    text_set_build(arena, (const struct text *)(const void *)named.bytes, named.length / sizeof(struct text), &coverage->named);
}

static bool any_path_matches(const struct coverage *coverage, const struct glob *glob)
{
    for (size_t i = 0; i < coverage->entries->count; i++) {
        if (glob_matches(glob, coverage->parts[i])) {
            return true;
        }
    }
    return false;
}

static void stale_includes(struct coverage *coverage)
{
    const struct layout_globs *include = &coverage->config->include;
    for (size_t i = 0; i < include->count; i++) {
        struct path_parts pattern = glob_split_path(coverage->context->arena, include->items[i].pattern);
        if (!layout_globs_match(&coverage->always, pattern) && !any_path_matches(coverage, &include->items[i].glob)) {
            add_finding(coverage->context, "stale-include", include->items[i].pattern,
                        "no file at the product head matches this include");
        }
    }
}

static int compare_lowered(const void *left, const void *right)
{
    const struct lowered *first = left;
    const struct lowered *second = right;
    int order = text_compare(first->lower, second->lower);
    return order != 0 ? order : first->index < second->index ? -1 : first->index > second->index;
}

static void case_collisions(struct coverage *coverage)
{
    struct arena *arena = coverage->context->arena;
    size_t count = coverage->entries->count;
    struct lowered *items = arena_allocate(arena, (count + 1) * sizeof *items);
    for (size_t i = 0; i < count; i++) {
        items[i] = (struct lowered){layout_lower(arena, coverage->entries->items[i].path), i};
    }
    qsort(items, count, sizeof *items, compare_lowered);
    for (size_t i = 0; i < count; i++) {
        bool before = i > 0 && text_equal(items[i - 1].lower, items[i].lower);
        bool after = i + 1 < count && text_equal(items[i + 1].lower, items[i].lower);
        if (before || after) {
            add_finding(coverage->context, "case-collision", repo_path_display(arena, coverage->entries->items[items[i].index].raw),
                        "differs only in letter case or Unicode form from another path");
        }
    }
}

static bool gate_excluded_directory(struct arena *arena, const struct layout_globs *always, struct text path)
{
    struct buffer inside;
    buffer_start(&inside, arena);
    buffer_add_text(&inside, path);
    buffer_add_string(&inside, "/x");
    return layout_is_gate_excluded(arena, always, buffer_text(&inside));
}

static const char *entry_rule(const struct coverage *coverage, size_t index, const char **reason)
{
    struct arena *arena = coverage->context->arena;
    const struct layout_entry *entry = &coverage->entries->items[index];
    if (json_is_string(entry->mode, "160000")) {
        *reason = "a submodule holds code the gate cannot read";
        return gate_excluded_directory(arena, &coverage->always, entry->path) ? NULL : "ungraded-path";
    }
    if (!layout_is_code_name(arena, entry->path) && !text_set_has(&coverage->named, entry->path)) {
        return NULL;
    }
    *reason = "code inside a path the gate always excludes";
    if (layout_is_gate_excluded(arena, &coverage->always, entry->path)) {
        return "ignored-code";
    }
    *reason = "product exclude covers a BUCK or C file";
    if (layout_globs_match(&coverage->config->exclude, coverage->parts[index])) {
        return "excluded-code";
    }
    *reason = "code outside layout.include";
    return layout_globs_match(&coverage->config->include, coverage->parts[index]) ? NULL : "ungraded-path";
}

void layout_coverage(struct judge_context *context, const struct product_config *config, const struct layout_entries *entries,
                     const struct layout_bucks *bucks)
{
    struct arena *arena = context->arena;
    struct coverage coverage = {context, config, entries, layout_always(arena), NULL, {NULL, 0}};
    coverage.parts = arena_allocate(arena, (entries->count + 1) * sizeof *coverage.parts);
    for (size_t i = 0; i < entries->count; i++) {
        coverage.parts[i] = glob_split_path(arena, entries->items[i].path);
    }
    named_files(&coverage, bucks);
    stale_includes(&coverage);
    case_collisions(&coverage);
    for (size_t i = 0; i < entries->count; i++) {
        const char *reason = NULL;
        const char *rule = entry_rule(&coverage, i, &reason);
        if (rule != NULL) {
            add_finding(context, rule, repo_path_display(arena, entries->items[i].raw), reason);
        }
    }
}
