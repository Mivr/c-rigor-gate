#include "buckfiles.h"

#include "layout_text.h"

#include <stdlib.h>
#include <string.h>

struct target_label {
    bool packaged;
    struct text package;
    struct text name;
    struct text here;
};

struct owner_index {
    struct buck_owner *items;
    size_t count;
};

typedef bool owner_check(const struct owner_index *index, struct text directory, struct text name);

static const char *const test_suffixes[] = {"", "_facts", "_facts_san", "_facts_msan", "_facts_tsan", "_results", "_coverage",
                                            "__lib", "__map", "_check"};

void buck_finding(const struct buck_site *site, const char *rule, const char *key, const char *value)
{
    struct arena *arena = site->walk->context->arena;
    const struct gate_result *result = site->walk->context->result;
    struct json_value *finding = judge_finding(site->walk->context, rule, SEVERITY_ERROR);
    json_put_literal(arena, finding, "path", result_shared_text(arena, result, "path", site->path));
    json_put_literal(arena, finding, "line", result_shared_integer(arena, result, "line", (long long)site->line));
    if (key != NULL) {
        json_put_literal(arena, finding, key, result_shared_text(arena, result, key, text_of(value)));
    }
}

void buck_walk_start(struct buck_walk *walk, struct judge_context *context)
{
    struct arena *arena = context->arena;
    walk->context = context;
    regex_compile(arena, "(:[A-Za-z0-9_.+-]+|//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+)", &walk->patterns.dep_label);
    regex_compile(arena, ":[A-Za-z0-9.+-][A-Za-z0-9_.+-]*", &walk->patterns.so_label);
    regex_compile(arena, "src/([A-Za-z0-9_+-]+|[A-Za-z0-9_+-]*\\*[A-Za-z0-9_+-]*)\\.[ch]", &walk->patterns.glob);
    struct buffer *lists[] = {&walk->tests, &walk->sims, &walk->sos, &walk->so_references, &walk->calls, &walk->names, &walk->structures};
    for (size_t i = 0; i < sizeof lists / sizeof lists[0]; i++) {
        buffer_start(lists[i], arena);
    }
}

static struct target_label split_label(struct text path, struct text label)
{
    struct target_label split = {false, {label.bytes, 0}, {label.bytes, 0}, layout_dirname(path)};
    if (!text_starts_with(label, text_of("//"))) {
        split.name = (struct text){label.bytes + 1, label.length - 1};
        return split;
    }
    struct text rest = {label.bytes + 2, label.length - 2};
    struct text name = text_after_last(rest, ':');
    size_t colon = rest.length - name.length;
    split.packaged = true;
    split.package = (struct text){rest.bytes, colon == 0 ? 0 : colon - 1};
    split.name = colon == 0 ? rest : name;
    return split;
}

static int compare_owners(const void *left, const void *right)
{
    const struct buck_owner *first = left;
    const struct buck_owner *second = right;
    int order = text_compare(first->directory, second->directory);
    return order != 0 ? order : text_compare(first->name, second->name);
}

static struct owner_index sorted_owners(const struct buffer *owners)
{
    struct owner_index index = {(struct buck_owner *)(void *)owners->bytes, owners->length / sizeof(struct buck_owner)};
    if (index.count > 0) {
        qsort(index.items, index.count, sizeof *index.items, compare_owners);
    }
    return index;
}

static bool has_owner(const struct owner_index *index, struct text directory, struct text name)
{
    struct buck_owner key = {directory, name};
    return index->count > 0 && bsearch(&key, index->items, index->count, sizeof key, compare_owners) != NULL;
}

static struct text without_suffix(struct text name, size_t length)
{
    return (struct text){name.bytes, name.length - length};
}

static bool test_owner(const struct owner_index *index, struct text directory, struct text name)
{
    for (size_t i = 0; i < sizeof test_suffixes / sizeof test_suffixes[0]; i++) {
        if (text_ends_with(name, text_of(test_suffixes[i])) && has_owner(index, directory, without_suffix(name, strlen(test_suffixes[i])))) {
            return true;
        }
    }
    return false;
}

static size_t shard_suffix(struct text name)
{
    size_t digits = 0;
    while (digits < name.length && name.bytes[name.length - 1 - digits] >= '0' && name.bytes[name.length - 1 - digits] <= '9') {
        digits++;
    }
    return digits > 0 && text_ends_with(without_suffix(name, digits), text_of("__shard")) ? digits + 7 : 0;
}

static bool sim_owner(const struct owner_index *index, struct text directory, struct text name)
{
    static const char *const suffixes[] = {"", "__bin", "__soak", "__facts_unit", "_facts", "_facts_san", "_facts_msan",
                                           "_facts_tsan"};
    for (size_t i = 0; i < sizeof suffixes / sizeof suffixes[0]; i++) {
        if (text_ends_with(name, text_of(suffixes[i])) && has_owner(index, directory, without_suffix(name, strlen(suffixes[i])))) {
            return true;
        }
    }
    size_t shard = shard_suffix(name);
    return shard > 0 && has_owner(index, directory, without_suffix(name, shard));
}

static bool names_owner(const struct owner_index *index, const struct buck_reference *reference, owner_check *check)
{
    struct target_label label = split_label(reference->path, reference->label);
    if (!label.packaged) {
        return check(index, label.here, label.name);
    }
    struct text package = label.package;
    if (check(index, package, label.name)) {
        return true;
    }
    for (size_t i = 0; i + 1 < package.length; i++) {
        struct text tail = {package.bytes + i + 1, package.length - i - 1};
        if (package.bytes[i] == '/' && check(index, tail, label.name)) {
            return true;
        }
    }
    return false;
}

static void owner_findings(struct buck_walk *walk, const struct buffer *owners, owner_check *check, const char *why)
{
    struct owner_index index = sorted_owners(owners);
    const struct buck_reference *calls = (const struct buck_reference *)(const void *)walk->calls.bytes;
    for (size_t i = 0; i < walk->calls.length / sizeof *calls; i++) {
        if (names_owner(&index, &calls[i], check)) {
            struct buck_site site = {walk, calls[i].path, calls[i].line};
            buck_finding(&site, "bad-argument", "why", why);
        }
    }
}

static void structure_findings(struct buck_walk *walk)
{
    static const char suffix[] = "_structure";
    struct owner_index names = sorted_owners(&walk->names);
    const struct buck_reference *declared = (const struct buck_reference *)(const void *)walk->structures.bytes;
    for (size_t i = 0; i < walk->structures.length / sizeof *declared; i++) {
        struct text name = declared[i].label;
        struct buck_site site = {walk, declared[i].path, declared[i].line};
        if (text_ends_with(name, text_of(suffix)) &&
            has_owner(&names, layout_dirname(declared[i].path), without_suffix(name, sizeof suffix - 1))) {
            buck_finding(&site, "bad-argument", "why", "value");
        }
    }
}

void buck_target_findings(struct buck_walk *walk)
{
    structure_findings(walk);
    owner_findings(walk, &walk->tests, test_owner, "test-target");
    owner_findings(walk, &walk->sims, sim_owner, "sim-target");
    struct owner_index sos = sorted_owners(&walk->sos);
    const struct buck_reference *references = (const struct buck_reference *)(const void *)walk->so_references.bytes;
    for (size_t i = 0; i < walk->so_references.length / sizeof *references; i++) {
        struct text label = references[i].label;
        struct text name = {label.bytes + (label.length > 0), label.length - (label.length > 0)};
        if (!has_owner(&sos, references[i].path, name)) {
            struct buck_site site = {walk, references[i].path, references[i].line};
            buck_finding(&site, "bad-argument", "why", "so");
        }
    }
}
