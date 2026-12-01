#include "decoupling_buck.h"

#include "buckfiles.h"
#include "layout_text.h"

#include <string.h>

enum { STRINGS_DEPTH_LIMIT = 988, GLOB_DEPTH_LIMIT = 979, FIRST_FILE_HEIGHT = PY_AST_LIMIT - 3 };

struct buck_reader {
    struct arena *arena;
    struct failure *failure;
    const struct buck_file *file;
    size_t extra_frames;
    const struct py_node *call;
    struct text kind;
};

static bool fail(const struct buck_reader *reader, size_t line, const char *why)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_text(&message, reader->file->path);
    buffer_add_string(&message, ": line ");
    buffer_add_unsigned(&message, line);
    buffer_add_string(&message, why);
    return failure_raise(reader->failure, "InternalError", buffer_text(&message));
}

static bool strings(const struct buck_reader *reader, const struct py_node *node, struct text_list *list)
{
    bool single = buck_is_string(node);
    if (!single && !buck_is_string_list(node)) {
        return fail(reader, node->line, ": not a string or a list of strings");
    }
    list->count = single ? 1 : node->count;
    list->items = arena_allocate(reader->arena, (list->count + 1) * sizeof *list->items);
    for (size_t i = 0; i < list->count; i++) {
        struct text value = single ? node->text : node->items[i]->text;
        list->items[i] = (struct text){arena_copy(reader->arena, value.bytes, value.length), value.length};
    }
    return true;
}

static size_t skip_stars(struct text pattern, size_t offset)
{
    while (offset < pattern.length && pattern.bytes[offset] == '*') {
        offset++;
    }
    return offset;
}

static bool glob_matches_name(struct text pattern, struct text name)
{
    size_t next = 0;
    size_t star = pattern.length;
    size_t resume = 0;
    size_t offset = 0;
    while (offset < name.length) {
        if (next < pattern.length && pattern.bytes[next] == '*') {
            star = next++;
            resume = offset;
        } else if (next < pattern.length && pattern.bytes[next] == name.bytes[offset]) {
            next++;
            offset++;
        } else if (star < pattern.length && name.bytes[resume] != '/') {
            next = star + 1;
            offset = ++resume;
        } else {
            return false;
        }
    }
    return skip_stars(pattern, next) == pattern.length;
}

static bool any_matches(const struct text_list *patterns, struct text name)
{
    for (size_t i = 0; i < patterns->count; i++) {
        if (glob_matches_name(patterns->items[i], name)) {
            return true;
        }
    }
    return false;
}

static void add_path(const struct buck_reader *reader, struct text name, struct buffer *found)
{
    struct text path = layout_join(reader->arena, reader->file->package, name);
    buffer_add(found, (const char *)&path, sizeof path);
}

static bool is_glob(const struct py_node *node)
{
    return node->kind == PY_CALL && buck_name_is(node->items[0], "glob") && buck_positional(node) == 1;
}

static bool add_glob(const struct buck_reader *reader, const struct py_node *argument, struct buffer *found)
{
    struct text_list patterns;
    const struct text_list *files = &reader->file->files;
    if (!strings(reader, argument, &patterns)) {
        return false;
    }
    for (size_t i = 0; i < files->count; i++) {
        if (any_matches(&patterns, files->items[i])) {
            add_path(reader, files->items[i], found);
        }
    }
    return true;
}

static bool add_files(const struct buck_reader *reader, const struct py_node *node, size_t depth, struct buffer *found)
{
    struct text_list names;
    if (depth + reader->extra_frames > (is_glob(node) ? GLOB_DEPTH_LIMIT : STRINGS_DEPTH_LIMIT)) {
        return failure_raise(reader->failure, "RecursionError", text_of("maximum recursion depth exceeded"));
    }
    if (node->kind == PY_BIN_OP && node->detail == PY_ADD) {
        return add_files(reader, node->items[0], depth + 1, found) && add_files(reader, node->items[1], depth + 1, found);
    }
    if (is_glob(node)) {
        return add_glob(reader, node->items[1], found);
    }
    if (!strings(reader, node, &names)) {
        return false;
    }
    for (size_t i = 0; i < names.count; i++) {
        add_path(reader, names.items[i], found);
    }
    return true;
}

static const struct py_node *value_of(const struct buck_reader *reader, const char *name)
{
    for (size_t i = buck_keyword_count(reader->call); i > 0; i--) {
        const struct py_node *keyword = buck_keyword_at(reader->call, i - 1);
        if (text_is(keyword->text, name)) {
            return keyword->items[0];
        }
    }
    return NULL;
}

static bool files(const struct buck_reader *reader, const char *name, struct text_list *list)
{
    const struct py_node *value = decoupling_is_generated(reader->kind) ? NULL : value_of(reader, name);
    struct buffer found;
    buffer_start(&found, reader->arena);
    if (value != NULL && !add_files(reader, value, 1, &found)) {
        return false;
    }
    *list = (struct text_list){(struct text *)(void *)found.bytes, found.length / sizeof(struct text)};
    return true;
}

static struct text label_of(const struct buck_reader *reader, struct text package, struct text tail)
{
    struct buffer label;
    buffer_start(&label, reader->arena);
    buffer_add_string(&label, "//");
    buffer_add_text(&label, package);
    buffer_add_text(&label, tail);
    buffer_trim(&label);
    return buffer_text(&label);
}

static bool labels(const struct buck_reader *reader, const char *name, struct text_list *list)
{
    const struct py_node *value = value_of(reader, name);
    *list = (struct text_list){NULL, 0};
    if (value != NULL && !strings(reader, value, list)) {
        return false;
    }
    for (size_t i = 0; i < list->count; i++) {
        struct text label = list->items[i];
        list->items[i] = label.length > 0 && label.bytes[0] == ':' ? label_of(reader, reader->file->package, label) : label;
    }
    return true;
}

static bool deps(const struct buck_reader *reader, struct text_list *list)
{
    struct text_list runtime = {NULL, 0};
    if ((text_is(reader->kind, "c_catalog") && !labels(reader, "runtime", &runtime)) || !labels(reader, "deps", list)) {
        return false;
    }
    if (runtime.count > 0) {
        struct text *joined = arena_allocate(reader->arena, (runtime.count + list->count) * sizeof *joined);
        memcpy(joined, runtime.items, runtime.count * sizeof *joined);
        if (list->count > 0) {
            memcpy(joined + runtime.count, list->items, list->count * sizeof *joined);
        }
        *list = (struct text_list){joined, runtime.count + list->count};
    }
    return true;
}

static bool is_named_call(const struct buck_reader *reader)
{
    bool named = buck_positional(reader->call) == 0 && value_of(reader, "name") != NULL;
    for (size_t i = 0; i < buck_keyword_count(reader->call); i++) {
        named = named && buck_keyword_at(reader->call, i)->has_text;
    }
    return named;
}

static bool target_label(const struct buck_reader *reader, struct decoupling_target *target)
{
    struct text_list name;
    if (!strings(reader, value_of(reader, "name"), &name)) {
        return false;
    }
    if (name.count == 0) {
        return failure_raise(reader->failure, "IndexError", text_of("list index out of range"));
    }
    target->label = label_of(reader, reader->file->package, buffer_wrapped(reader->arena, ":", name.items[0], ""));
    target->package = (struct text){target->label.bytes + 2, target->label.length - 2 - text_after_last(target->label, ':').length - 1};
    target->private_prefix = layout_join(reader->arena, target->package, text_of("src/"));
    return true;
}

static bool read_target(const struct buck_reader *reader, struct decoupling_target *target)
{
    memset(target, 0, sizeof *target);
    target->kind = reader->kind;
    if (!is_named_call(reader)) {
        return fail(reader, reader->call->line, ": a macro call takes keyword arguments and a name");
    }
    return target_label(reader, target) && deps(reader, &target->deps) && files(reader, "srcs", &target->srcs) &&
           files(reader, "headers", &target->headers) && labels(reader, "exported_deps", &target->exported_deps);
}

static bool read_statement(struct buck_reader *reader, const struct py_node *statement, struct buffer *targets)
{
    const struct py_node *call = statement->kind == PY_EXPR ? statement->items[0] : statement;
    if (call->kind != PY_CALL || call->items[0]->kind != PY_NAME) {
        return fail(reader, statement->line, ": not a macro call");
    }
    reader->call = call;
    reader->kind = buck_macro(call->items[0]->text);
    if (reader->kind.length == 0) {
        return buck_name_is(call->items[0], "load") || fail(reader, statement->line, ": not a gate macro");
    }
    struct decoupling_target target;
    if (!read_target(reader, &target)) {
        return false;
    }
    buffer_add(targets, (const char *)&target, sizeof target);
    return true;
}

static bool parse_failure(const struct buck_reader *reader, enum py_parse_result parsed)
{
    struct text path = reader->file->path;
    struct text message = parsed == PY_PARSE_UNDECIDED
                              ? buffer_wrapped(reader->arena, "decoupling: cannot decide whether a \\N{...} name in ", path, " is known to Python")
                              : buffer_wrapped(reader->arena, "", path, ": not a build file the gate can read");
    return failure_raise(reader->failure, "InternalError", message);
}

static bool read_statements(struct buck_reader *reader, const struct py_node *module, struct buffer *targets)
{
    for (size_t i = 0; i < module->count; i++) {
        if (!read_statement(reader, module->items[i], targets)) {
            return false;
        }
    }
    return true;
}

bool decoupling_buck_targets(struct arena *arena, const struct decoupling_tree *tree, const struct buck_file *file,
                             struct buffer *targets)
{
    struct buck_reader reader = {arena, tree->failure, file, tree->extra_frames, NULL, {"", 0}};
    struct arena scratch;
    struct text bytes;
    struct py_node *module = NULL;
    if (!tree->read(tree->state, file->path, &bytes)) {
        return false;
    }
    arena_open(&scratch);
    bool named = memchr(file->path.bytes, '\0', file->path.length) == NULL;
    size_t height = tree->builds_read ? PY_AST_LIMIT : FIRST_FILE_HEIGHT;
    enum py_parse_result parsed = named ? py_parse(&scratch, bytes, height, &module) : PY_PARSE_ERROR;
    bool valid = parsed == PY_PARSE_OK ? read_statements(&reader, module, targets) : parse_failure(&reader, parsed);
    arena_close(&scratch);
    return valid;
}
