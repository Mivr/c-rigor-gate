#include "gen_report.h"

#include "json_write.h"
#include "mutant_ids.h"
#include "name_table.h"
#include "sha256.h"

#include <stdlib.h>

static void put_text(struct arena *arena, struct json_value *object, const char *key, struct text value)
{
    json_put_literal(arena, object, key, json_string(arena, value));
}

static void put_size(struct arena *arena, struct json_value *object, const char *key, size_t value)
{
    json_put_literal(arena, object, key, json_integer(arena, (long long)value));
}

bool file_names_show(struct work work, const struct file_names *names, struct text path, struct text *shown)
{
    struct output_tree tree;
    *shown = path;
    bool compiler_buffer = path.length > 0 && path.bytes[0] == '<';
    if (compiler_buffer || roots_hold(names->system_roots, path) || output_root_tree(work.arena, &names->output_root, path, &tree)) {
        return true;
    }
    return product_root_relative(work, &names->root, path, shown);
}

static struct json_value *render_functions(const struct generator *generator, const struct json_value *mutants)
{
    struct arena *arena = generator->work.arena;
    struct json_value *mutated = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < mutants->count; i++) {
        name_table_add(arena, mutated, json_get_literal(mutants->items[i], "function")->string);
    }
    struct json_value *rendered = json_new(arena, JSON_ARRAY);
    const struct live_function *functions = generator->functions.items;
    for (size_t i = 0; i < generator->functions.count; i++) {
        struct json_value *object = json_new(arena, JSON_OBJECT);
        put_text(arena, object, "name", functions[i].name);
        put_size(arena, object, "line", functions[i].line);
        if (json_get(mutated, functions[i].name) == NULL) {
            put_text(arena, object, "reason", text_of("no-mutable-token"));
        }
        json_append(arena, rendered, object);
    }
    return rendered;
}

static bool render_skipped(const struct generator *generator, const struct file_names *names, struct json_value *rendered)
{
    struct arena *arena = generator->work.arena;
    const struct skipped_function *skipped = generator->skipped.items;
    for (size_t i = 0; i < generator->skipped.count; i++) {
        struct text file;
        if (!file_names_show(generator->work, names, skipped[i].file, &file)) {
            return false;
        }
        struct json_value *object = json_new(arena, JSON_OBJECT);
        put_text(arena, object, "name", skipped[i].name);
        put_text(arena, object, "file", file);
        put_text(arena, object, "reason", text_of(skipped[i].reason));
        json_append(arena, rendered, object);
    }
    return true;
}

static int compare_hidden(const void *left, const void *right)
{
    const struct hidden_code *first = left;
    const struct hidden_code *second = right;
    int order = (first->line > second->line) - (first->line < second->line);
    order = order != 0 ? order : text_compare(first->macro, second->macro);
    order = order != 0 ? order : text_compare(first->function, second->function);
    return order != 0 ? order : text_compare(first->defined_in, second->defined_in);
}

static bool render_hidden(struct generator *generator, const struct file_names *names, struct json_value *rendered)
{
    struct arena *arena = generator->work.arena;
    struct hidden_code *hidden = generator->hidden.items;
    for (size_t i = 0; i < generator->hidden.count; i++) {
        if (!file_names_show(generator->work, names, hidden[i].defined_in, &hidden[i].defined_in)) {
            return false;
        }
    }
    if (generator->hidden.count > 1) {
        qsort(hidden, generator->hidden.count, sizeof *hidden, compare_hidden);
    }
    for (size_t i = 0; i < generator->hidden.count; i++) {
        struct json_value *object = json_new(arena, JSON_OBJECT);
        put_text(arena, object, "function", hidden[i].function);
        put_text(arena, object, "macro", hidden[i].macro);
        put_size(arena, object, "line", hidden[i].line);
        put_text(arena, object, "defined_in", hidden[i].defined_in);
        json_append(arena, rendered, object);
    }
    return true;
}

static struct json_value *header_read_object(struct arena *arena, const struct header_read *read, struct text file)
{
    struct json_value *object = json_new(arena, JSON_OBJECT);
    put_text(arena, object, "file", file);
    put_size(arena, object, "begin", read->begin);
    put_size(arena, object, "end", read->end);
    put_text(arena, object, "name", read->name);
    put_text(arena, object, "function", read->function);
    json_put_literal(arena, object, "uses", read->uses);
    return object;
}

static bool render_header_reads(const struct generator *generator, const struct file_names *names, struct json_value *rendered)
{
    struct arena *arena = generator->work.arena;
    const struct header_read *reads = generator->header_reads.items;
    for (size_t i = 0; i < generator->header_reads.count; i++) {
        struct text file;
        bool outside = roots_hold(names->system_roots, reads[i].file) || text_starts_with(reads[i].file, text_of("<"));
        if (outside) {
            continue;
        }
        if (!file_names_show(generator->work, names, reads[i].file, &file)) {
            return false;
        }
        json_append(arena, rendered, header_read_object(arena, &reads[i], file));
    }
    return true;
}

static void put_header_reads(struct arena *arena, struct json_value *report, struct json_value *header_reads)
{
    if (header_reads->count > 0) {
        json_put_literal(arena, report, "header_constants", header_reads);
    }
}

static struct json_value *report_head(const struct generator *generator, struct text file)
{
    struct arena *arena = generator->work.arena;
    struct json_value *report = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, report, "schema", json_integer(arena, 1));
    put_text(arena, report, "file", file);
    struct buffer hash;
    buffer_start(&hash, arena);
    sha256_hex(&hash, generator->source.data);
    put_text(arena, report, "sha256", buffer_text(&hash));
    return report;
}

bool gen_report_render(struct generator *generator, const struct file_names *names, struct text *contents)
{
    struct arena *arena = generator->work.arena;
    struct json_value *mutants = json_new(arena, JSON_ARRAY);
    struct json_value *skipped = json_new(arena, JSON_ARRAY);
    struct json_value *hidden = json_new(arena, JSON_ARRAY);
    struct json_value *header_reads = json_new(arena, JSON_ARRAY);
    struct text file;
    if (!file_names_show(generator->work, names, generator->main, &file) || !mutant_ids_render(generator, file, mutants) ||
        !render_skipped(generator, names, skipped) || !render_hidden(generator, names, hidden) ||
        !render_header_reads(generator, names, header_reads)) {
        return false;
    }
    struct json_value *report = report_head(generator, file);
    put_size(arena, report, "definitions", generator->claimed.outside.count);
    json_put_literal(arena, report, "functions", render_functions(generator, mutants));
    json_put_literal(arena, report, "skipped", skipped);
    json_put_literal(arena, report, "hidden", hidden);
    json_put_literal(arena, report, "mutants", mutants);
    put_header_reads(arena, report, header_reads);
    return json_canonical_bytes(arena, report, contents, NULL);
}
