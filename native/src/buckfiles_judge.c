#include "buckfiles_judge.h"

#include "buckfiles.h"
#include "directory.h"
#include "gitfacts.h"
#include "json_read.h"
#include "layout_text.h"
#include "product_layout.h"
#include "third_party.h"

enum buck_frames { PRODUCT_FRAMES = 1 };

struct buck_roles {
    const char *view;
    const char *third;
    const char *gitfacts;
    const char *product;
    const struct json_value *product_paths;
};

static bool allowed_list(struct judge_context *context, const char *third, const char *name, struct text_set *lines)
{
    return third_party_labels(context->arena, directory_join(context->arena, third, text_of(name)), lines, context->failure);
}

static bool refuse_type(struct judge_context *context, const struct json_value *item)
{
    struct buffer message;
    buffer_start(&message, context->arena);
    buffer_add_string(&message, "normalize() argument 2 must be str, not ");
    buffer_add_string(&message, item->kind == JSON_NULL ? "None" : json_type_name(item));
    return failure_raise(context->failure, "TypeError", buffer_text(&message));
}

static bool read_buck(struct judge_context *context, const char *view, struct text path, struct layout_buck *buck)
{
    struct text bytes;
    if (!layout_read(context->arena, layout_join(context->arena, text_of(view), path), &bytes, context->failure)) {
        return false;
    }
    *buck = (struct layout_buck){path, layout_replaced(context->arena, bytes)};
    return true;
}

static bool read_bucks(struct judge_context *context, const struct buck_roles *roles, struct layout_bucks *bucks)
{
    const struct json_value *items = NULL;
    if (!pyaccess_items(judge_access(context), roles->product_paths, &items)) {
        return false;
    }
    bucks->items = arena_allocate(context->arena, (items->count + 1) * sizeof *bucks->items);
    bucks->count = 0;
    for (size_t i = 0; i < items->count; i++) {
        const struct json_value *item = items->items[i];
        if (item->kind != JSON_STRING) {
            return refuse_type(context, item);
        }
        if (layout_is_build_file(context->arena, item->string) &&
            !read_buck(context, roles->view, item->string, &bucks->items[bucks->count++])) {
            return false;
        }
    }
    return true;
}

static bool layout_findings(struct judge_context *context, const struct buck_roles *roles)
{
    struct gitfacts facts;
    if (!gitfacts_load(context->arena, roles->gitfacts, &facts, context->failure)) {
        return false;
    }
    struct layout_entries entries = {arena_allocate(context->arena, (facts.tree_count + 1) * sizeof(struct layout_entry)),
                                     facts.tree_count};
    for (size_t i = 0; i < facts.tree_count; i++) {
        struct text raw = facts.tree[i].path;
        entries.items[i] = (struct layout_entry){raw, layout_escaped(context->arena, raw), facts.tree[i].mode};
    }
    struct layout_bucks bucks;
    struct product_config config;
    if (!read_bucks(context, roles, &bucks) || !product_load_deeper(context, roles->product, PRODUCT_FRAMES, &config)) {
        return false;
    }
    layout_coverage(context, &config, &entries, &bucks);
    return true;
}

static bool read_roles(struct judge_context *context, struct buck_roles *roles)
{
    const char *plan = NULL;
    struct json_value *document = NULL;
    struct json_value *paths = NULL;
    bool read = judge_path(context, "view", &roles->view) && judge_path(context, "third_party", &roles->third) &&
                judge_path(context, "plan", &plan) && judge_read_json(context, plan, &document) &&
                pyaccess_key(judge_access(context), document, "product_paths", &paths);
    roles->product_paths = paths;
    return read;
}

bool buckfiles_judge(struct judge_context *context)
{
    struct buck_roles roles = {NULL, NULL, NULL, NULL, NULL};
    struct text_set allowed;
    struct text_set test_allowed;
    struct buck_walk *walk = arena_allocate(context->arena, sizeof *walk);
    if (!read_roles(context, &roles) || !allowed_list(context, roles.third, "ALLOWED_LABELS", &allowed) ||
        !allowed_list(context, roles.third, "ALLOWED_TEST_LABELS", &test_allowed)) {
        return false;
    }
    buck_walk_start(walk, context);
    walk->allowed = &allowed;
    walk->test_allowed = &test_allowed;
    if (!buck_walk_root(walk, roles.view) || !judge_path(context, "product", &roles.product) ||
        !judge_path(context, "gitfacts", &roles.gitfacts) || !layout_findings(context, &roles)) {
        return false;
    }
    const struct json_value *items = NULL;
    pyaccess_items(judge_access(context), roles.product_paths, &items);
    json_put_literal(context->arena, context->result->metadata, "files", json_integer(context->arena, (long long)items->count));
    return true;
}
