#include "policy.h"

#include "facts.h"
#include "file_io.h"
#include "directory.h"
#include "pycheck.h"
#include "pyint.h"
#include "pyrepr.h"
#include "repo_path.h"
#include "toml_read.h"
#include "utf8.h"

#include <stdlib.h>
#include <string.h>

static const char *const target_keys[] = {"class", "srcs", "sizes", "seed", "deps"};
static const char *const cost_classes[] = {"O(1)", "O(log n)", "O(n)", "O(n log n)"};

struct perf_parse {
    const struct policy_reader *reader;
    struct text label;
    struct text name;
};

static bool fail_target(const struct perf_parse *parse, const char *why, const struct text *src, const char *tail)
{
    struct buffer message;
    policy_why(parse->reader, &message, "module ", parse->label);
    buffer_add_string(&message, " perf ");
    buffer_add_text(&message, parse->name);
    buffer_add_string(&message, ": ");
    buffer_add_string(&message, why);
    if (src != NULL) {
        pyrepr_text(&message, *src);
    }
    buffer_add_string(&message, tail);
    return policy_fail(parse->reader, &message);
}

static bool has_content(struct text value)
{
    size_t offset = 0;
    while (offset < value.length) {
        size_t length = 1;
        if (!utf8_is_python_space(utf8_decode(value, offset, &length))) {
            return true;
        }
        offset += length;
    }
    return false;
}

static bool plain_source(struct text src)
{
    bool suffix = src.length >= 2 && memcmp(src.bytes + src.length - 2, ".c", 2) == 0;
    bool colon = memchr(src.bytes, ':', src.length) != NULL;
    return suffix && !colon && src.bytes[0] != '@';
}

static bool check_source(const struct perf_parse *parse, struct text src, const struct json_value *text)
{
    const char *reason = repo_path_unsafe_reason(src);
    if (reason != NULL || !plain_source(src)) {
        struct buffer tail;
        policy_why(parse->reader, &tail, " must be a plain relative path ending in .c", text_of(""));
        if (reason != NULL) {
            buffer_add_string(&tail, " (");
            buffer_add_string(&tail, reason);
            buffer_add_byte(&tail, ')');
        }
        buffer_add(&tail, "", 0);
        return fail_target(parse, "src ", &src, tail.bytes);
    }
    if (text->kind != JSON_STRING || !has_content(text->string) || text->string.length > ((size_t)1 << 20)) {
        return fail_target(parse, "src ", &src, " must be non-empty text of at most 1048576 bytes");
    }
    return true;
}

static bool check_sources(const struct perf_parse *parse, const struct json_value *srcs)
{
    if (srcs->kind != JSON_OBJECT || srcs->count == 0) {
        return fail_target(parse, "srcs must be a table of file name = text", NULL, "");
    }
    for (size_t i = 0; i < srcs->count; i++) {
        if (!check_source(parse, srcs->members[i].key, srcs->members[i].value)) {
            return false;
        }
    }
    return true;
}

static bool sizes_increase(const struct json_value *sizes)
{
    bool valid = sizes->kind == JSON_ARRAY && sizes->count >= 2 && sizes->count <= 8;
    for (size_t i = 0; valid && i < sizes->count; i++) {
        const struct json_value *size = sizes->items[i];
        valid = json_is_natural(size) && !json_number_equals(size, 0);
        valid = valid && (i == 0 || json_integer_compare(sizes->items[i - 1], size) < 0);
    }
    return valid;
}

static bool known_module(const struct perf_parse *parse, struct text dep)
{
    const struct json_value *modules = parse->reader->modules;
    return modules != NULL && modules->kind == JSON_OBJECT && json_get(modules, dep) != NULL;
}

static bool named_before(const struct json_value *deps, size_t index)
{
    bool found = false;
    for (size_t i = 0; i < index; i++) {
        found = found || text_equal(deps->items[i]->string, deps->items[index]->string);
    }
    return found;
}

static bool check_dep(const struct perf_parse *parse, const struct json_value *deps, size_t index)
{
    struct text dep = deps->items[index]->string;
    if (!text_starts_with(dep, text_of("//")) || memchr(dep.bytes, ':', dep.length) == NULL) {
        return fail_target(parse, "dep ", &dep, " must be a label //package:name of the product");
    }
    if (!known_module(parse, dep)) {
        return fail_target(parse, "dep ", &dep, " is not a module of the policy");
    }
    if (text_equal(dep, parse->label) || named_before(deps, index)) {
        return fail_target(parse, "dep ", &dep, " is the module itself or named twice");
    }
    return true;
}

static bool check_deps(const struct perf_parse *parse, const struct json_value *deps)
{
    if (deps == NULL) {
        return true;
    }
    if (!json_is_string_list(deps)) {
        return fail_target(parse, "deps must be a list of labels", NULL, "");
    }
    bool good = true;
    for (size_t i = 0; good && i < deps->count; i++) {
        good = check_dep(parse, deps, i);
    }
    return good;
}

static bool has_keys(const struct json_value *entry)
{
    struct name_list allowed = {target_keys, 5};
    bool found = pycheck_only_keys(entry, allowed);
    for (size_t i = 0; found && i < 4; i++) {
        found = json_get_literal(entry, target_keys[i]) != NULL;
    }
    return found;
}

static bool check_shape(const struct perf_parse *parse, const struct json_value *entry)
{
    if (!regex_fullmatch(&parse->reader->perf_name, parse->name)) {
        return fail_target(parse, "a perf target name matches [a-z][a-z0-9_]*", NULL, "");
    }
    return has_keys(entry) || fail_target(parse, "needs the keys class, seed, sizes, srcs, and may have deps", NULL, "");
}

static bool check_target(const struct perf_parse *parse, const struct json_value *entry)
{
    struct name_list classes = {cost_classes, 4};
    if (!check_shape(parse, entry)) {
        return false;
    }
    const struct json_value *cost = json_get_literal(entry, "class");
    if (cost->kind != JSON_STRING || !pycheck_name_in(cost->string, classes)) {
        return fail_target(parse, "class must be one of O(1), O(log n), O(n), O(n log n)", NULL, "");
    }
    if (!check_sources(parse, json_get_literal(entry, "srcs"))) {
        return false;
    }
    if (!sizes_increase(json_get_literal(entry, "sizes"))) {
        return fail_target(parse, "sizes must be 2 to 8 increasing positive integers", NULL, "");
    }
    if (!pyint_is_unsigned_word(json_get_literal(entry, "seed"))) {
        return fail_target(parse, "seed must be in [0, 2^64)", NULL, "");
    }
    return check_deps(parse, json_get_literal(entry, "deps"));
}

bool policy_perf_parse(const struct policy_reader *reader, struct text label, const struct json_value *table)
{
    const struct json_value *perf = json_get_literal(table, "perf");
    if (perf == NULL) {
        return true;
    }
    if (perf->kind != JSON_OBJECT) {
        struct buffer why;
        policy_why(reader, &why, "module ", label);
        buffer_add_string(&why, ": perf must be a table of tables");
        return policy_fail(reader, &why);
    }
    struct json_member *sorted = json_sorted_members(reader->arena, perf);
    for (size_t i = 0; i < perf->count; i++) {
        struct perf_parse parse = {reader, label, sorted[i].key};
        if (!check_target(&parse, sorted[i].value)) {
            return false;
        }
    }
    return true;
}

static bool fail_budget(struct arena *arena, struct failure *failure, const char *path, struct buffer *why)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, path);
    buffer_add_text(&message, buffer_text(why));
    return failure_raise(failure, "InternalError", buffer_text(&message));
}

static bool budget_entry(const struct policy_reader *reader, const char *path, const struct json_member *member,
                         struct policy *policy)
{
    struct buffer why;
    const struct json_value *max_bytes = json_get_literal(member->value, "max_bytes");
    if (!regex_fullmatch(&reader->label, member->key)) {
        policy_why(reader, &why, ": bad binary label ", text_of(""));
        pyrepr_text(&why, member->key);
        return fail_budget(reader->arena, reader->failure, path, &why);
    }
    if (member->value->kind != JSON_OBJECT || member->value->count != 1 || max_bytes == NULL) {
        policy_why(reader, &why, ": [binary.", member->key);
        buffer_add_string(&why, "] must have exactly `max_bytes`");
        return fail_budget(reader->arena, reader->failure, path, &why);
    }
    if (!json_is_natural(max_bytes)) {
        policy_why(reader, &why, ": max_bytes of ", member->key);
        buffer_add_string(&why, " must be a non-negative integer");
        return fail_budget(reader->arena, reader->failure, path, &why);
    }
    struct labelled_value entry = {member->key, (struct json_value *)(size_t)max_bytes};
    policy->ram_budget.items[policy->ram_budget.count++] = entry;
    return true;
}

static bool budget_document(const struct policy_reader *reader, const char *path, const struct json_value *document,
                            struct policy *policy)
{
    struct buffer why;
    const struct json_value *binary = json_get_literal(document, "binary");
    if (document->count != (binary != NULL ? 1u : 0u)) {
        policy_why(reader, &why, ": only a [binary.\"//x:y\"] table is allowed", text_of(""));
        return fail_budget(reader->arena, reader->failure, path, &why);
    }
    binary = binary != NULL ? binary : json_new(reader->arena, JSON_OBJECT);
    if (binary->kind != JSON_OBJECT) {
        policy_why(reader, &why, ": `binary` must be a table of tables", text_of(""));
        return fail_budget(reader->arena, reader->failure, path, &why);
    }
    policy->ram_budget.items = arena_allocate(reader->arena, (binary->count + 1) * sizeof *policy->ram_budget.items);
    for (size_t i = 0; i < binary->count; i++) {
        if (!budget_entry(reader, path, &binary->members[i], policy)) {
            return false;
        }
    }
    return true;
}

static bool parse_budget(const struct policy_reader *reader, const char *path, struct text bytes, struct policy *policy)
{
    struct json_value *document = NULL;
    struct failure inner;
    failure_clear(&inner);
    struct toml_input input = {bytes, 2};
    if (!toml_parse_deeper(reader->arena, input, &document, &inner)) {
        if (!failure_is_value_error(&inner) || strcmp(inner.kind, "UnicodeDecodeError") == 0) {
            return failure_raise(reader->failure, inner.kind, inner.message);
        }
        struct buffer why;
        policy_why(reader, &why, " is not valid TOML: ", inner.message);
        return fail_budget(reader->arena, reader->failure, path, &why);
    }
    return budget_document(reader, path, document, policy);
}

const char *policy_ram_budget_beside(struct arena *arena, const char *policy_path)
{
    const char *path = directory_join(arena, path_parent(arena, policy_path), text_of("ram-budget.toml"));
    return path_lexists(path) ? path : NULL;
}

bool policy_ram_budget(struct arena *arena, const char *path, struct policy *policy, struct failure *failure)
{
    struct policy_reader reader;
    memset(&reader, 0, sizeof reader);
    reader.arena = arena;
    reader.failure = failure;
    struct text bytes;
    policy->has_ram_budget = path != NULL;
    policy->ram_budget.count = 0;
    if (!policy->has_ram_budget) {
        return true;
    }
    if (path_is_link(path) || !file_is_regular(path)) {
        struct buffer why;
        policy_why(&reader, &why, ": not a regular file", text_of(""));
        return fail_budget(arena, failure, path, &why);
    }
    return regex_compile(arena, "[A-Za-z0-9_.-]*//[A-Za-z0-9_./+-]*:[A-Za-z0-9_.+-]+", &reader.label) &&
           file_read(arena, path, &bytes, failure) && utf8_require_valid(arena, bytes, failure) &&
           parse_budget(&reader, path, bytes, policy);
}
