#include "verdict_unused.h"

#include "pyvalue.h"
#include "text_set.h"

#include <stdlib.h>

struct used_stems {
    struct text_set names;
    struct json_value *others;
};

struct stem_owner {
    const struct json_value *stem;
    const struct approval *approval;
};

static const struct json_value *listed_by(const struct json_value *document)
{
    return json_get_literal(json_get_literal(document, "metadata"), "approvals_used");
}

static size_t listed_count(const struct gate_documents *documents)
{
    size_t count = 0;
    for (size_t i = 0; i < documents->order->count; i++) {
        const struct json_value *listed = listed_by(documents->items[i]);
        count += listed != NULL && listed->kind == JSON_ARRAY ? listed->count : 0;
    }
    return count;
}

struct used_collector {
    struct judge_context *context;
    struct text *names;
    size_t count;
    struct json_value *others;
};

static bool take_listed(struct used_collector *collector, const struct json_value *listed)
{
    for (size_t i = 0; listed != NULL && listed->kind == JSON_ARRAY && i < listed->count; i++) {
        struct json_value *stem = listed->items[i];
        if (!pyvalue_hashable(judge_access(collector->context), stem)) {
            return false;
        }
        if (stem->kind == JSON_STRING) {
            collector->names[collector->count++] = stem->string;
        } else {
            json_append(collector->context->arena, collector->others, stem);
        }
    }
    return true;
}

static bool collect_used(struct judge_context *context, const struct gate_documents *documents, struct used_stems *used)
{
    struct used_collector collector = {context, arena_allocate(context->arena, (listed_count(documents) + 1) * sizeof(struct text)), 0,
                                       json_new(context->arena, JSON_ARRAY)};
    for (size_t i = 0; i < documents->order->count; i++) {
        if (!take_listed(&collector, listed_by(documents->items[i]))) {
            return false;
        }
    }
    text_set_build(context->arena, collector.names, collector.count, &used->names);
    used->others = collector.others;
    return true;
}

static bool is_used(const struct used_stems *used, const struct json_value *stem)
{
    if (stem->kind == JSON_STRING) {
        return text_set_has(&used->names, stem->string);
    }
    for (size_t i = 0; i < used->others->count; i++) {
        if (pyvalue_equal(used->others->items[i], stem)) {
            return true;
        }
    }
    return false;
}

static int compare_owners(const void *left, const void *right)
{
    const struct stem_owner *first = left;
    const struct stem_owner *second = right;
    return (first->stem > second->stem) - (first->stem < second->stem);
}

static struct stem_owner *owners_of(struct arena *arena, const struct approval_set *approvals)
{
    struct stem_owner *owners = arena_allocate(arena, (approvals->count + 1) * sizeof *owners);
    for (size_t i = 0; i < approvals->count; i++) {
        owners[i] = (struct stem_owner){approvals->valid[i].fields[APPROVAL_STEM], &approvals->valid[i]};
    }
    qsort(owners, approvals->count, sizeof *owners, compare_owners);
    return owners;
}

static const char *unused_reason(const struct gate_documents *documents)
{
    for (size_t i = 0; i < documents->order->count; i++) {
        if (documents->items[i] == NULL) {
            return "gate_not_run";
        }
    }
    return "not_used";
}

static struct json_value *unused_finding(struct arena *arena, const struct approval *approval, const char *reason)
{
    struct json_value *finding = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, finding, "rule", json_literal(arena, "unused-approval"));
    json_put_literal(arena, finding, "severity", json_literal(arena, "info"));
    json_put_literal(arena, finding, "kind", approval->fields[APPROVAL_KIND]);
    json_put_literal(arena, finding, "stem", approval->fields[APPROVAL_STEM]);
    json_put_literal(arena, finding, "scope", approval->fields[APPROVAL_SCOPE]);
    json_put_literal(arena, finding, "reason", json_literal(arena, reason));
    return finding;
}

static bool sorted_stems(struct judge_context *context, const struct approval_set *approvals, struct json_value ***stems)
{
    *stems = arena_allocate(context->arena, (approvals->count + 1) * sizeof **stems);
    for (size_t i = 0; i < approvals->count; i++) {
        (*stems)[i] = approvals->valid[i].fields[APPROVAL_STEM];
    }
    return pyvalue_sort(judge_access(context), *stems, approvals->count);
}

bool verdict_unused_approvals(struct judge_context *context, const struct approval_set *approvals, const struct gate_documents *documents,
                              struct json_value **unused)
{
    struct used_stems used;
    struct json_value **stems = NULL;
    if (!collect_used(context, documents, &used) || !sorted_stems(context, approvals, &stems)) {
        return false;
    }
    const struct stem_owner *owners = owners_of(context->arena, approvals);
    *unused = json_new(context->arena, JSON_ARRAY);
    for (size_t i = 0; i < approvals->count; i++) {
        struct stem_owner wanted = {stems[i], NULL};
        const struct stem_owner *owner = bsearch(&wanted, owners, approvals->count, sizeof *owners, compare_owners);
        if (!pyvalue_hashable(judge_access(context), stems[i])) {
            return false;
        }
        if (!is_used(&used, stems[i])) {
            json_append(context->arena, *unused, unused_finding(context->arena, owner->approval, unused_reason(documents)));
        }
    }
    return true;
}
