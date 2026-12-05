#include "baseline_approvals.h"

#include "directory.h"
#include "files.h"
#include "json_read.h"

#include <stdlib.h>
#include <sys/stat.h>

static const char approval_suffix[] = ".json";

static bool read_scope(struct pyaccess access, const char *path, struct text *scope)
{
    struct text bytes;
    struct json_value *document = NULL;
    struct failure problem;
    failure_clear(&problem);
    if (!file_read(access.arena, path, &bytes, access.failure)) {
        return false;
    }
    if (!json_parse(access.arena, bytes, &document, &problem)) {
        return failure_is_value_error(&problem) || pyaccess_raise(access, problem.kind, problem.message);
    }
    const struct json_value *value = json_get_literal(document, "scope");
    *scope = value != NULL && value->kind == JSON_STRING ? value->string : text_of("");
    return true;
}

static bool take_scope(struct pyaccess access, const char *path, struct text *scope)
{
    mode_t type = 0;
    *scope = text_of("");
    return files_look(access.arena, path, &type, access.failure) && (!S_ISREG(type) || read_scope(access, path, scope));
}

static bool is_approval_name(struct text name)
{
    size_t suffix = sizeof approval_suffix - 1;
    return text_ends_with(name, text_of(approval_suffix)) && baselines_is_sha256((struct text){name.bytes, name.length - suffix});
}

static int compare_named(const void *left, const void *right)
{
    const struct named_version *first = left;
    const struct named_version *second = right;
    int order = text_compare(first->digest, second->digest);
    return order != 0 ? order : text_compare(first->stem, second->stem);
}

static void add_named(struct named_versions *named, struct text digest, struct text name)
{
    if (baselines_is_sha256(digest)) {
        named->items[named->count++] = (struct named_version){digest, {name.bytes, name.length - sizeof approval_suffix + 1}};
    }
}

static bool take_names(struct pyaccess access, const char *directory, struct text prefix, struct named_versions *named)
{
    struct directory_listing listing;
    if (!directory_list(access.arena, directory, &listing, access.failure)) {
        return false;
    }
    named->items = arena_allocate(access.arena, (listing.count + 1) * sizeof *named->items);
    for (size_t i = 0; i < listing.count; i++) {
        struct text name = listing.names[i];
        struct text scope = text_of("");
        if (is_approval_name(name) && !take_scope(access, directory_join(access.arena, directory, name), &scope)) {
            return false;
        }
        if (text_starts_with(scope, prefix)) {
            add_named(named, (struct text){scope.bytes + prefix.length, scope.length - prefix.length}, name);
        }
    }
    return true;
}

bool baseline_approvals_versions(struct pyaccess access, const char *directory, struct text prefix, struct named_versions *named)
{
    mode_t type = 0;
    *named = (struct named_versions){NULL, 0};
    if (directory != NULL && !files_look_behind(access.arena, directory, &type, access.failure)) {
        return false;
    }
    if (!S_ISDIR(type)) {
        return true;
    }
    if (!take_names(access, directory, prefix, named)) {
        return false;
    }
    qsort(named->items, named->count, sizeof *named->items, compare_named);
    return true;
}

bool baseline_approvals_conflict(const struct named_versions *named)
{
    return named->count > 1 && !text_equal(named->items[0].digest, named->items[named->count - 1].digest);
}
