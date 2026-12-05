#include "buffer.h"
#include "directives.h"
#include "file_io.h"
#include "gate_headers.h"
#include "header_names.h"
#include "json_read.h"
#include "json_write.h"
#include "labels.h"
#include "layout_text.h"
#include "lexer.h"
#include "macro_shape.h"
#include "paths.h"
#include "product_root.h"
#include "pytext.h"
#include "scanned_files.h"
#include "text_set.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct probe {
    const char *name;
    struct json_value *(*run)(struct work work, const struct json_value *request);
};

static struct text member(const struct json_value *request, const char *key)
{
    const struct json_value *value = json_get_literal(request, key);
    return value == NULL || value->kind != JSON_STRING ? text_of("") : value->string;
}

static struct list texts(struct arena *arena, const struct json_value *request, const char *key)
{
    struct list found = {NULL, 0, 0};
    const struct json_value *value = json_get_literal(request, key);
    for (size_t i = 0; value != NULL && i < value->count; i++) {
        list_add_text(arena, &found, value->items[i]->string);
    }
    return found;
}

static void append_text(struct arena *arena, struct json_value *array, struct text value)
{
    json_append(arena, array, json_string(arena, value));
}

static struct text new_lines(struct arena *arena, struct text value)
{
    struct buffer kept;
    buffer_start(&kept, arena);
    buffer_add(&kept, "", 0);
    for (size_t i = 0; i < value.length; i++) {
        buffer_add(&kept, value.bytes + i, value.bytes[i] == '\n' ? 1 : 0);
    }
    return buffer_text(&kept);
}

static struct json_value *probe_lex(struct work work, const struct json_value *request)
{
    static const char *const kinds[] = {"code", "raw", "literal", "comment", "open", "newline"};
    struct json_value *pieces = json_new(work.arena, JSON_ARRAY);
    struct lexer *lexer = arena_allocate(work.arena, sizeof *lexer);
    struct piece piece;
    lexer_open(lexer, work.arena, member(request, "text"));
    while (lexer_next(lexer, &piece)) {
        struct json_value *item = json_new(work.arena, JSON_ARRAY);
        json_append(work.arena, item, json_literal(work.arena, kinds[piece.kind]));
        bool comment = strcmp(kinds[piece.kind], "comment") == 0 || strcmp(kinds[piece.kind], "open") == 0;
        append_text(work.arena, item, comment ? new_lines(work.arena, piece.text) : piece.text);
        json_append(work.arena, item, json_integer(work.arena, (long long)piece.line));
        json_append(work.arena, pieces, item);
    }
    return pieces;
}

static struct json_value *probe_refusals(struct work work, const struct json_value *request)
{
    struct json_value *found = json_new(work.arena, JSON_ARRAY);
    struct list refusals = {NULL, 0, 0};
    if (!source_refusals(work, member(request, "text"), &refusals)) {
        return NULL;
    }
    const struct refusal *items = refusals.items;
    for (size_t i = 0; i < refusals.count; i++) {
        struct json_value *item = json_new(work.arena, JSON_ARRAY);
        json_append(work.arena, item, json_integer(work.arena, (long long)items[i].line));
        json_append(work.arena, item, json_literal(work.arena, items[i].rule));
        json_append(work.arena, item, json_literal(work.arena, items[i].reason));
        json_append(work.arena, found, item);
    }
    return found;
}

static struct json_value *names_json(struct names *names, const struct id_map *found)
{
    struct text_set set;
    struct json_value *array = json_new(names->arena, JSON_ARRAY);
    struct text *spellings = arena_allocate(names->arena, (found->pairs.count + 1) * sizeof *spellings);
    for (size_t i = 0; i < found->pairs.count; i++) {
        spellings[i] = names_spelling(names, id_map_key(found, i));
    }
    text_set_build(names->arena, spellings, found->pairs.count, &set);
    for (size_t i = 0; i < set.count; i++) {
        append_text(names->arena, array, set.items[i]);
    }
    return array;
}

static struct json_value *probe_header(struct work work, const struct json_value *request)
{
    struct names names;
    struct list lines = {NULL, 0, 0};
    struct id_map every = {{NULL, 0, 0}, NULL, 0};
    struct id_map late = every;
    struct json_value *found = json_new(work.arena, JSON_ARRAY);
    names_open(&names, work.arena);
    if (!logical_lines(work, member(request, "text"), &lines)) {
        return NULL;
    }
    header_names_in_lines(&names, &lines, &every);
    header_late_names_in_lines(&names, &lines, &late);
    json_append(work.arena, found, names_json(&names, &every));
    json_append(work.arena, found, names_json(&names, &late));
    return found;
}

static struct json_value *probe_macro(struct work work, const struct json_value *request)
{
    struct names names;
    names_open(&names, work.arena);
    return json_boolean(work.arena, macro_shape_is_allowed(&names, member(request, "text")));
}

static struct json_value *probe_label(struct work work, const struct json_value *request)
{
    struct label_cells cells = {member(request, "gate"), member(request, "product")};
    return json_string(work.arena, label_bind(work.arena, member(request, "label"), &cells));
}

static struct json_value *optional_text(struct arena *arena, bool present, struct text value)
{
    return present ? json_string(arena, value) : json_new(arena, JSON_NULL);
}

static struct json_value *probe_path(struct work work, const struct json_value *request)
{
    struct file_rules rules;
    struct output_tree tree = {{"", 0}, {"", 0}, {"", 0}};
    struct text path = member(request, "path");
    struct text tail = path;
    struct json_value *found = json_new(work.arena, JSON_ARRAY);
    memset(&rules, 0, sizeof rules);
    rules.gate_markers = texts(work.arena, request, "gate_markers");
    rules.vendor_markers = texts(work.arena, request, "vendor_markers");
    rules.product_root.cell = member(request, "cell");
    output_root_open(work.arena, text_of("v2"), member(request, "base"), &rules.output_root);
    bool placed = output_root_tree(work.arena, &rules.output_root, path, &tree);
    bool vendor = output_root_vendor_tail(work.arena, &rules.output_root, &rules.vendor_markers, &tail);
    append_text(work.arena, found, layout_normpath(work.arena, path));
    append_text(work.arena, found, path_display(work.arena, path));
    json_append(work.arena, found, optional_text(work.arena, placed, tree.kind));
    json_append(work.arena, found, optional_text(work.arena, placed, tree.cell));
    json_append(work.arena, found, optional_text(work.arena, placed, tree.tail));
    json_append(work.arena, found, optional_text(work.arena, vendor, tail));
    json_append(work.arena, found, json_boolean(work.arena, path_is_gate(work.arena, &rules, path)));
    return found;
}

static struct json_value *probe_relative(struct work work, const struct json_value *request)
{
    struct product_root root = {.cell = member(request, "cell")};
    struct text relative;
    struct json_value *found = json_new(work.arena, JSON_ARRAY);
    if (!product_root_open(work, member(request, "root"), member(request, "base"), &root) ||
        !product_root_relative(work, &root, member(request, "path"), &relative)) {
        return NULL;
    }
    append_text(work.arena, found, relative);
    json_append(work.arena, found, json_boolean(work.arena, product_root_holds(&root, member(request, "path"))));
    return found;
}

static const struct probe probes[] = {
    {"lex", probe_lex},     {"refusals", probe_refusals}, {"header", probe_header},     {"macro", probe_macro},
    {"label", probe_label}, {"path", probe_path},         {"relative", probe_relative},
};

static struct json_value *answer(struct work work, const struct json_value *request)
{
    for (size_t i = 0; i < sizeof probes / sizeof probes[0]; i++) {
        if (!text_is(member(request, "probe"), probes[i].name)) {
            continue;
        }
        failure_clear(work.failure);
        struct json_value *found = probes[i].run(work, request);
        if (found != NULL) {
            return found;
        }
        struct json_value *problem = json_new(work.arena, JSON_OBJECT);
        json_put_literal(work.arena, problem, "error", json_literal(work.arena, work.failure->kind));
        json_put_literal(work.arena, problem, "message", json_string(work.arena, work.failure->message));
        return problem;
    }
    return json_new(work.arena, JSON_NULL);
}

static bool answer_all(struct work work, const char *path)
{
    struct text input;
    struct json_value *requests;
    if (!file_read(work.arena, path, &input, work.failure) || !json_parse(work.arena, input, &requests, work.failure)) {
        return false;
    }
    for (size_t i = 0; i < requests->count; i++) {
        struct text line;
        struct json_value *found = answer(work, requests->items[i]);
        failure_clear(work.failure);
        if (!json_canonical_bytes(work.arena, found, &line, work.failure) || fwrite(line.bytes, 1, line.length, stdout) != line.length) {
            return false;
        }
    }
    return requests->count > 0;
}

int main(int argument_count, char **arguments)
{
    struct arena arena;
    struct failure failure;
    arena_open(&arena);
    failure_clear(&failure);
    struct work work = {&arena, &failure};
    bool done = argument_count == 2 && answer_all(work, arguments[1]);
    if (!done) {
        fprintf(stderr, "scan_probe: %s\n", argument_count == 2 ? failure.message.bytes : "usage: scan_probe REQUESTS.json");
    }
    arena_close(&arena);
    return done ? EXIT_SUCCESS : EXIT_FAILURE;
}
