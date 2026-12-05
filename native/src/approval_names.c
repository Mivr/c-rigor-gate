#include "approval_names.h"

#include "repo_path.h"

#include <string.h>

enum { APPROVAL_HASH_LENGTH = 64 };

static bool is_lower_hex(char character)
{
    return (character >= '0' && character <= '9') || (character >= 'a' && character <= 'f');
}

bool approval_names_is_approval_file(struct text base_name)
{
    static const char *const suffixes[] = {".json", ".json.sig", ".json.human.sig"};
    if (base_name.length < APPROVAL_HASH_LENGTH) {
        return false;
    }
    for (size_t i = 0; i < APPROVAL_HASH_LENGTH; i++) {
        if (!is_lower_hex(base_name.bytes[i])) {
            return false;
        }
    }
    struct text suffix = {base_name.bytes + APPROVAL_HASH_LENGTH, base_name.length - APPROVAL_HASH_LENGTH};
    for (size_t i = 0; i < sizeof suffixes / sizeof suffixes[0]; i++) {
        if (text_is(suffix, suffixes[i])) {
            return true;
        }
    }
    return false;
}

void approval_names_findings(struct judge_context *context, const struct git_tree_entry *tree, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (approval_names_is_approval_file(text_after_last(tree[i].path, '/'))) {
            struct json_value *finding = judge_finding(context, "approval-in-repo", SEVERITY_ERROR);
            struct text shown = repo_path_display(context->arena, tree[i].path);
            json_put_literal(context->arena, finding, "path", json_string(context->arena, shown));
        }
    }
}
