#include "regressions.h"

#include "buffer.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "results_dir.h"

#include <stdlib.h>

struct regression_patterns {
    struct regex label;
    struct regex value;
};

static int compare_regressions(const void *left, const void *right)
{
    return text_compare(((const struct regression *)left)->label, ((const struct regression *)right)->label);
}

static bool bad_entry(struct judge_context *context, const char *path, const struct regression_rules *rules, struct text label)
{
    struct buffer why;
    buffer_start(&why, context->arena);
    buffer_add_string(&why, "bad entry for ");
    pyrepr_text(&why, label);
    buffer_add_string(&why, rules->entry);
    buffer_add_byte(&why, '\0');
    return results_fail(context, rules->gate, text_of(path), why.bytes);
}

static bool entry_valid(struct arena *arena, const struct regression_patterns *patterns, const struct json_member *member,
                        struct regression *entry)
{
    entry->label = member->key;
    return regex_fullmatch(&patterns->label, member->key) &&
           pycheck_names(arena, member->value, &patterns->value, &entry->values) == PYCHECK_NAMES_VALID;
}

static bool read_entries(struct judge_context *context, const char *path, const struct regression_rules *rules, struct regressions *found)
{
    struct json_value *document = NULL;
    struct regression_patterns patterns;
    if (!regex_compile(context->arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &patterns.label) ||
        !regex_compile(context->arena, rules->pattern, &patterns.value) || !results_json(context, path, true, &document)) {
        return false;
    }
    if (document->kind != JSON_OBJECT) {
        return results_fail(context, rules->gate, text_of(path), rules->object);
    }
    found->items = arena_allocate(context->arena, (document->count + 1) * sizeof *found->items);
    for (size_t i = 0; i < document->count; i++) {
        if (!entry_valid(context->arena, &patterns, &document->members[i], &found->items[i])) {
            return bad_entry(context, path, rules, document->members[i].key);
        }
        found->count++;
    }
    qsort(found->items, found->count, sizeof *found->items, compare_regressions);
    return true;
}

bool regressions_load(struct judge_context *context, const char *path, const struct regression_rules *rules, struct regressions *found)
{
    found->items = NULL;
    found->count = 0;
    return path == NULL || read_entries(context, path, rules, found);
}
