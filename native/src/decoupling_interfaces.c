#include "decoupling_run.h"

#include "decoupling_scan.h"

#include <stdlib.h>
#include <string.h>

struct indexed_declaration {
    struct text text;
    size_t index;
};

struct interface_run {
    struct decoupling_run *run;
    struct decoupling_model base;
};

struct header_pair {
    struct interface_run *run;
    struct text module;
    struct text path;
    struct source_declarations base;
    struct source_declarations head;
    bool *kept;
};

static struct json_value *header_finding(const struct header_pair *pair, const char *reason)
{
    struct judge_context *context = pair->run->run->context;
    struct json_value *finding = judge_target_finding(context, "interface-changed", pair->module);
    json_put_text(context->arena, finding, "module", pair->module);
    json_put_text(context->arena, finding, "file", pair->path);
    json_put_text(context->arena, finding, "reason", text_of(reason));
    return finding;
}

static int compare_declarations(const void *left, const void *right)
{
    const struct indexed_declaration *first = left;
    const struct indexed_declaration *second = right;
    int order = text_compare(first->text, second->text);
    return order != 0 ? order : (first->index > second->index) - (first->index < second->index);
}

static struct indexed_declaration *sorted(struct arena *arena, const struct source_declarations *found)
{
    struct indexed_declaration *items = arena_allocate(arena, (found->count + 1) * sizeof *items);
    for (size_t i = 0; i < found->count; i++) {
        items[i] = (struct indexed_declaration){found->items[i].text, i};
    }
    if (found->count > 0) {
        qsort(items, found->count, sizeof *items, compare_declarations);
    }
    return items;
}

static size_t next_equal(const struct indexed_declaration *items, size_t count, struct indexed_declaration wanted)
{
    size_t low = 0;
    size_t high = count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        if (compare_declarations(&items[middle], &wanted) < 0) {
            low = middle + 1;
        } else {
            high = middle;
        }
    }
    return low < count && text_equal(items[low].text, wanted.text) ? items[low].index : count;
}

static void lost_findings(struct header_pair *pair)
{
    struct arena *arena = pair->run->run->context->arena;
    const struct indexed_declaration *items = sorted(arena, &pair->head);
    size_t position = 0;
    pair->kept = arena_allocate(arena, pair->head.count + 1);
    memset(pair->kept, 0, pair->head.count + 1);
    for (size_t i = 0; i < pair->base.count; i++) {
        struct indexed_declaration wanted = {pair->base.items[i].text, position};
        size_t found = next_equal(items, pair->head.count, wanted);
        if (found < pair->head.count) {
            pair->kept[found] = true;
            position = found + 1;
            continue;
        }
        json_put_literal(arena, header_finding(pair, "declaration"), "line", json_integer(arena, (long long)pair->base.items[i].line));
    }
}

static struct text_set base_names(const struct header_pair *pair)
{
    struct interface_run *run = pair->run;
    struct arena *arena = run->run->context->arena;
    struct text_set names;
    struct buffer found;
    buffer_start(&found, arena);
    for (size_t i = 0; i < pair->base.count; i++) {
        decoupling_identifiers(&run->base.lexer, pair->base.items[i].text, &found);
    }
    text_set_build(arena, (const struct text *)(const void *)found.bytes, found.length / sizeof(struct text), &names);
    return names;
}

static void shadow_findings(const struct header_pair *pair, const struct buffer *defined)
{
    struct arena *arena = pair->run->run->context->arena;
    struct text_set shadows;
    if (defined->length == 0) {
        return;
    }
    struct text_set names = base_names(pair);
    text_set_build(arena, (const struct text *)(const void *)defined->bytes, defined->length / sizeof(struct text), &shadows);
    for (size_t i = 0; i < shadows.count; i++) {
        if (text_set_has(&names, shadows.items[i])) {
            json_put_text(arena, header_finding(pair, "macro-shadows"), "name", shadows.items[i]);
        }
    }
}

static void extended_finding(const struct header_pair *pair, size_t added)
{
    struct judge_context *context = pair->run->run->context;
    struct json_value *finding = judge_finding(context, "interface-extended", SEVERITY_INFO);
    json_put_text(context->arena, finding, "target", pair->module);
    json_put_text(context->arena, finding, "module", pair->module);
    json_put_text(context->arena, finding, "file", pair->path);
    json_put_literal(context->arena, finding, "declarations", json_integer(context->arena, (long long)added));
}

static void added_findings(const struct header_pair *pair)
{
    struct buffer defined;
    size_t added = 0;
    bool pragma = false;
    buffer_start(&defined, pair->run->run->context->arena);
    for (size_t i = 0; i < pair->head.count; i++) {
        struct text text = pair->head.items[i].text;
        struct text name;
        added += pair->kept[i] ? 0 : 1;
        pragma = pragma || (!pair->kept[i] && text_starts_with(text, text_of("# pragma")));
        if (!pair->kept[i] && decoupling_defined_name(text, &name)) {
            buffer_add(&defined, (const char *)&name, sizeof name);
        }
    }
    shadow_findings(pair, &defined);
    if (pragma) {
        header_finding(pair, "pragma");
    }
    if (added > 0) {
        extended_finding(pair, added);
    }
}

static bool judge_header(struct interface_run *run, struct text module, struct text path)
{
    struct arena *arena = run->run->context->arena;
    struct header_pair pair = {run, module, path, {NULL, 0}, {NULL, 0}, NULL};
    struct text text;
    bool present = text_set_has(&run->run->head.paths, path);
    if (present && !decoupling_text(&run->run->head, path, &text)) {
        return false;
    }
    if (!present) {
        header_finding(&pair, "header-removed");
        return decoupling_text(&run->base, path, &text);
    }
    pair.head = decoupling_declarations(arena, &run->base.lexer, text);
    if (!decoupling_text(&run->base, path, &text)) {
        return false;
    }
    pair.base = decoupling_declarations(arena, &run->base.lexer, text);
    lost_findings(&pair);
    added_findings(&pair);
    return true;
}

static bool judge_module(struct interface_run *run, size_t module)
{
    struct text_set headers;
    if (!decoupling_frozen_headers(&run->base, module, &headers)) {
        return false;
    }
    for (size_t i = 0; i < headers.count; i++) {
        if (!judge_header(run, run->base.targets[module].label, headers.items[i])) {
            return false;
        }
    }
    return true;
}

bool decoupling_judge_interfaces(struct decoupling_run *run, struct json_value *frozen)
{
    struct interface_run *interfaces = arena_allocate(run->context->arena, sizeof *interfaces);
    interfaces->run = run;
    if (!decoupling_freezes(&run->config)) {
        return true;
    }
    if (!decoupling_base_model(run->context, run->head.tree.builds_read, &interfaces->base)) {
        return false;
    }
    struct decoupling_modules modules = decoupling_frozen_modules(&interfaces->base, &run->config);
    for (size_t i = 0; i < modules.count; i++) {
        struct text label = interfaces->base.targets[modules.targets[i]].label;
        if (decoupling_find(&run->head, label) == decoupling_no_target) {
            continue;
        }
        json_append(run->context->arena, frozen, json_string(run->context->arena, label));
        if (!judge_module(interfaces, modules.targets[i])) {
            return false;
        }
    }
    return true;
}
