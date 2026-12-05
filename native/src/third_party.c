#include "third_party.h"

#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "judge.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "utf8.h"

#include <string.h>

static const char *const name_pattern = "[A-Za-z_][A-Za-z0-9_]*";

struct line_source {
    struct arena *arena;
    struct failure *failure;
    const char *path;
};

static bool fail_at(const struct line_source *source, const char *path, const char *why)
{
    struct buffer message;
    buffer_start(&message, source->arena);
    buffer_add_string(&message, path);
    buffer_add_string(&message, why);
    return failure_raise(source->failure, "InternalError", buffer_text(&message));
}

static size_t split_lines(struct text body, struct text *lines)
{
    size_t count = 0;
    size_t start = 0;
    for (size_t i = 0; i <= body.length; i++) {
        if (i == body.length || body.bytes[i] == '\n') {
            lines[count].bytes = body.bytes + start;
            lines[count++].length = i - start;
            start = i + 1;
        }
    }
    return count;
}

static bool check_lines(const struct line_source *source, struct text body, const struct list_file *file,
                        const struct regex *pattern)
{
    const char *what = file->what;
    struct text_set *set = file->lines;
    struct text *lines = arena_allocate(source->arena, (body.length + 2) * sizeof *lines);
    size_t count = split_lines(body, lines);
    for (size_t i = 0; i < count; i++) {
        if (!regex_fullmatch(pattern, lines[i])) {
            struct buffer message;
            buffer_start(&message, source->arena);
            buffer_add_string(&message, ": not a valid ");
            buffer_add_string(&message, what);
            buffer_add_string(&message, ": ");
            pyrepr_text(&message, lines[i]);
            buffer_add(&message, "", 0);
            return fail_at(source, source->path, message.bytes);
        }
    }
    return text_set_build(source->arena, lines, count, set) || fail_at(source, source->path, ": duplicate entry");
}

static bool is_utf8(struct arena *arena, struct text bytes)
{
    struct failure ignored;
    failure_clear(&ignored);
    return utf8_require_valid(arena, bytes, &ignored);
}

static bool check_text(const struct line_source *source, struct text bytes, const struct list_file *file,
                       const struct regex *pattern)
{
    if (!is_utf8(source->arena, bytes)) {
        return fail_at(source, file->path, ": not UTF-8");
    }
    if (bytes.length == 0) {
        return true;
    }
    if (bytes.bytes[bytes.length - 1] != '\n') {
        return fail_at(source, file->path, ": missing final newline");
    }
    struct text body = {bytes.bytes, bytes.length - 1};
    return check_lines(source, body, file, pattern);
}

bool third_party_lines(struct arena *arena, struct failure *failure, const struct list_file *file, struct text_set *lines)
{
    struct line_source source = {arena, failure, file->path};
    struct text bytes;
    struct regex compiled;
    lines->items = NULL;
    lines->count = 0;
    if (path_is_link(file->path) || !file_is_regular(file->path)) {
        return fail_at(&source, file->path, ": not a regular file");
    }
    if (!file_read(arena, file->path, &bytes, failure) || !regex_compile(arena, file->pattern, &compiled)) {
        return false;
    }
    struct list_file target = {file->path, file->pattern, file->what, lines};
    return check_text(&source, bytes, &target, &compiled);
}

struct third_party_load {
    struct arena *arena;
    struct failure *failure;
    const char *directory;
    struct third_party *third;
};

static const char *library_directory(const struct third_party_load *load, struct text label)
{
    struct text tail = text_after_last(label, '/');
    const char *colon = memchr(tail.bytes, ':', tail.length);
    struct text name = {tail.bytes, colon == NULL ? tail.length : (size_t)(colon - tail.bytes)};
    return directory_join(load->arena, load->directory, name);
}

static bool read_list(const struct third_party_load *load, const char *path, struct list_file file, struct text_set *lines)
{
    file.path = path;
    return third_party_lines(load->arena, load->failure, &file, lines);
}

static bool library_lifetime(const struct third_party_load *load, const char *library, struct text_set *exports,
                             struct text_set *types)
{
    const char *exports_path = directory_join(load->arena, library, text_of("LIFETIME_EXPORTS"));
    const char *types_path = directory_join(load->arena, library, text_of("LIFETIME_TYPES"));
    bool has_exports = path_lexists(exports_path);
    struct line_source source = {load->arena, load->failure, library};
    exports->count = 0;
    types->count = 0;
    if (has_exports != path_lexists(types_path)) {
        return fail_at(&source, library, ": LIFETIME_EXPORTS and LIFETIME_TYPES go together");
    }
    if (!has_exports) {
        return true;
    }
    if (!read_list(load, exports_path, (struct list_file){NULL, name_pattern, "function name", NULL}, exports) ||
        !read_list(load, types_path, (struct list_file){NULL, name_pattern, "type name", NULL}, types)) {
        return false;
    }
    return (exports->count > 0 && types->count > 0) || fail_at(&source, library, ": a lifetime list may not be empty");
}

static bool lifetime_lists(const struct third_party_load *load)
{
    struct third_party *third = load->third;
    third->lifetime_exports.count = 0;
    third->lifetime_types.count = 0;
    for (size_t i = 0; i < third->allowed.count; i++) {
        struct text_set exports;
        struct text_set types;
        if (!library_lifetime(load, library_directory(load, third->allowed.items[i]), &exports, &types)) {
            return false;
        }
        third->lifetime_exports = text_set_join(load->arena, &third->lifetime_exports, &exports);
        third->lifetime_types = text_set_join(load->arena, &third->lifetime_types, &types);
    }
    return true;
}

static bool registrations(const struct third_party_load *load)
{
    struct third_party *third = load->third;
    third->registration_calls.count = 0;
    for (size_t i = 0; i < third->allowed.count; i++) {
        const char *path = directory_join(load->arena, library_directory(load, third->allowed.items[i]), text_of("REGISTRATION_CALLS"));
        struct text_set calls;
        struct line_source source = {load->arena, load->failure, path};
        if (!path_lexists(path)) {
            continue;
        }
        if (!read_list(load, path, (struct list_file){NULL, name_pattern, "function name", NULL}, &calls)) {
            return false;
        }
        if (calls.count == 0) {
            return fail_at(&source, path, ": a registration list may not be empty");
        }
        third->registration_calls = text_set_join(load->arena, &third->registration_calls, &calls);
    }
    return true;
}

bool third_party_labels(struct arena *arena, const char *path, struct text_set *labels, struct failure *failure)
{
    const struct list_file file = {path, "gate//third_party/[a-z0-9_]+:[a-z0-9_]+", "label", labels};
    return third_party_lines(arena, failure, &file, labels);
}

static bool label_lists(const struct third_party_load *load)
{
    struct third_party *third = load->third;
    const char *allowed = directory_join(load->arena, load->directory, text_of("ALLOWED_LABELS"));
    const char *test_allowed = directory_join(load->arena, load->directory, text_of("ALLOWED_TEST_LABELS"));
    if (!third_party_labels(load->arena, allowed, &third->allowed, load->failure) ||
        !third_party_labels(load->arena, test_allowed, &third->test_allowed, load->failure)) {
        return false;
    }
    struct text_set shared = text_set_meet(load->arena, &third->allowed, &third->test_allowed);
    third->trusted = text_set_join(load->arena, &third->allowed, &third->test_allowed);
    if (shared.count == 0) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, load->arena);
    buffer_add_string(&message, "ALLOWED_LABELS and ALLOWED_TEST_LABELS share an entry: ");
    pycheck_texts(&message, shared.items, shared.count);
    return failure_raise(load->failure, "InternalError", buffer_text(&message));
}

bool third_party_load(struct arena *arena, const char *directory, struct third_party *third, struct failure *failure)
{
    struct third_party_load load = {arena, failure, directory, third};
    if (!directory_exists(directory)) {
        struct buffer message;
        buffer_start(&message, arena);
        buffer_add_string(&message, "third-party directory not found: ");
        buffer_add_string(&message, directory);
        return failure_raise(failure, "InternalError", buffer_text(&message));
    }
    return label_lists(&load) && lifetime_lists(&load) &&
           read_list(&load, directory_join(arena, directory, text_of("RESERVED_PREFIXES")),
                     (struct list_file){NULL, "[A-Za-z][A-Za-z0-9_]*_", "prefix", NULL}, &third->prefixes) &&
           registrations(&load);
}

static bool is_runtime(struct text label)
{
    return text_is(label, "gate//rt:require") || text_is(label, "gate//rt:conv");
}

static struct facts_list empty_list(struct arena *arena, size_t capacity)
{
    struct facts_list list = {arena_allocate(arena, (capacity + 1) * sizeof *list.items), 0};
    return list;
}

void third_party_split_quietly(struct arena *arena, const struct facts_set *facts, const struct third_party *third,
                               struct facts_split *split)
{
    split->products = empty_list(arena, facts->count);
    split->libraries = empty_list(arena, facts->count);
    split->dropped = empty_list(arena, facts->count);
    for (size_t i = 0; i < facts->count; i++) {
        const struct facts *item = &facts->items[i];
        if (is_runtime(item->label)) {
            continue;
        }
        if (!text_is(item->kind, "c_third_party")) {
            split->products.items[split->products.count++] = item;
        } else if (text_set_has(&third->trusted, item->label)) {
            split->libraries.items[split->libraries.count++] = item;
        } else {
            split->dropped.items[split->dropped.count++] = item;
        }
    }
}

void third_party_split(struct judge_context *context, const struct facts_set *facts, const struct third_party *third,
                       struct facts_split *split)
{
    third_party_split_quietly(context->arena, facts, third, split);
    for (size_t i = 0; i < split->dropped.count; i++) {
        struct json_value *finding = judge_finding(context, "third-party-not-allowed", SEVERITY_ERROR);
        json_put_literal(context->arena, finding, "target", json_string(context->arena, split->dropped.items[i]->label));
    }
}

const struct facts *facts_list_find(const struct facts_list *list, struct text label)
{
    size_t low = 0;
    size_t high = list->count;
    while (low < high) {
        size_t middle = low + (high - low) / 2;
        int order = text_compare(list->items[middle]->label, label);
        if (order == 0) {
            return list->items[middle];
        }
        low = order < 0 ? middle + 1 : low;
        high = order < 0 ? high : middle;
    }
    return NULL;
}
