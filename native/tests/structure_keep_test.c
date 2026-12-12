#include "buffer.h"
#include "directory.h"
#include "file_io.h"
#include "json_compact.h"
#include "structure_data.h"

#include <stdio.h>
#include <string.h>

struct walk {
    struct buffer out;
    struct arena *arena;
    struct failure *failure;
};

static void put_text(struct walk *walk, const char *name, struct text value)
{
    buffer_add_string(&walk->out, name);
    buffer_add_byte(&walk->out, ' ');
    buffer_add_text(&walk->out, value);
    buffer_add_byte(&walk->out, '\n');
}

static void put_number(struct walk *walk, const char *name, const struct json_value *value)
{
    struct text bytes = text_of("null");
    if (value != NULL && !json_compact_bytes(walk->arena, value, &bytes, walk->failure)) {
        bytes = text_of("unprintable");
    }
    put_text(walk, name, bytes);
}

static void put_flag(struct walk *walk, const char *name, bool flag)
{
    put_text(walk, name, text_of(flag ? "true" : "false"));
}

static void put_type(struct walk *walk, const char *name, const struct text *type)
{
    put_text(walk, name, type == NULL ? text_of("null") : *type);
}

static void put_texts(struct walk *walk, const char *name, const struct text *items, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        put_text(walk, name, items[i]);
    }
}

static void walk_facts(struct walk *walk, const char *name, const struct structure_facts *facts)
{
    for (size_t i = 0; i < facts->count; i++) {
        const struct structure_fact *fact = &facts->items[i];
        put_text(walk, name, fact->file);
        put_number(walk, "  line", fact->line);
        put_text(walk, "  kind", fact->kind);
        put_text(walk, "  name", fact->name);
        put_text(walk, "  from", fact->from);
        put_text(walk, "  target", fact->target);
        put_text(walk, "  scope", fact->scope);
        put_text(walk, "  linkage", fact->linkage);
        put_flag(walk, "  flag", fact->flag);
    }
}

static void walk_sites(struct walk *walk, const char *name, const struct structure_sites *sites)
{
    for (size_t i = 0; i < sites->count; i++) {
        put_text(walk, name, sites->items[i].target);
        put_text(walk, "  file", sites->items[i].file);
        put_number(walk, "  line", sites->items[i].line);
        put_type(walk, "  type", sites->items[i].type);
    }
}

static void walk_conversions(struct walk *walk, const char *name, const struct structure_conversions *conversions)
{
    put_flag(walk, name, conversions->present);
    for (size_t i = 0; i < conversions->count; i++) {
        const struct structure_conversion *conversion = &conversions->items[i];
        put_text(walk, "  file", conversion->file);
        put_number(walk, "  line", conversion->line);
        put_text(walk, "  kind", conversion->kind);
        put_flag(walk, "  typed", conversion->typed);
        put_texts(walk, "  type", conversion->types, conversion->type_count);
    }
}

static void walk_calls(struct walk *walk, const struct structure_function *function)
{
    for (size_t i = 0; i < function->call_count; i++) {
        put_text(walk, "call", function->calls[i].target);
        put_flag(walk, "  fp_args", function->calls[i].fp_args);
    }
    for (size_t i = 0; i < function->vendor_count; i++) {
        const struct structure_vendor *vendor = &function->vendor[i];
        put_text(walk, "vendor", vendor->target);
        put_text(walk, "  lib", vendor->lib);
        put_texts(walk, "  pass", vendor->passes, vendor->pass_count);
        put_flag(walk, "  opaque", vendor->opaque);
        put_number(walk, "  line", vendor->line);
    }
}

static void walk_function_numbers(struct walk *walk, const struct structure_function *function)
{
    put_text(walk, "function", function->name);
    put_text(walk, "  key", function->key);
    put_text(walk, "  file", function->file);
    put_number(walk, "  line", function->line);
    put_number(walk, "  end_line", function->end_line);
    put_number(walk, "  body_lines", function->body_lines);
    put_flag(walk, "  split", function->split);
    put_flag(walk, "  macro", function->macro);
    put_number(walk, "  params", function->params);
    put_number(walk, "  nesting", function->nesting);
    put_number(walk, "  cyclomatic", function->cyclomatic);
    put_number(walk, "  statements", function->statements);
    put_type(walk, "  type", function->type);
}

static void walk_function(struct walk *walk, const struct structure_function *function)
{
    walk_function_numbers(walk, function);
    walk_calls(walk, function);
    walk_sites(walk, "indirect", &function->indirect);
    walk_sites(walk, "ref", &function->refs);
    walk_conversions(walk, "conversions", &function->conversions);
    walk_facts(walk, "pointer_cast", &function->pointer_casts);
    walk_facts(walk, "int_cast", &function->int_casts);
    walk_facts(walk, "union", &function->unions);
    walk_facts(walk, "side_effect", &function->side_effects);
    walk_facts(walk, "plain_char", &function->plain_chars);
}

static void walk_unit(struct walk *walk, const struct structure_unit *unit)
{
    put_text(walk, "unit", unit->src);
    for (size_t i = 0; i < unit->file_count; i++) {
        put_text(walk, "file", unit->files[i].path);
        put_number(walk, "  lines", unit->files[i].lines);
        put_number(walk, "  bytes", unit->files[i].bytes);
        put_number(walk, "  longest_line", unit->files[i].longest_line);
    }
    for (size_t i = 0; i < unit->function_count; i++) {
        walk_function(walk, &unit->functions[i]);
    }
    walk_sites(walk, "unit ref", &unit->refs);
    walk_conversions(walk, "unit conversions", &unit->conversions);
    walk_facts(walk, "unit pointer_cast", &unit->pointer_casts);
    walk_facts(walk, "unit union", &unit->unions);
    walk_facts(walk, "name", &unit->names);
    walk_facts(walk, "declared_type", &unit->declared_types);
    put_texts(walk, "gate_file", unit->gate_files, unit->gate_file_count);
    walk_facts(walk, "unit int_cast", &unit->int_casts);
    walk_facts(walk, "catalog", &unit->catalogs);
    walk_facts(walk, "catalog_cast", &unit->catalog_casts);
}

static void walk_structure(struct walk *walk, const struct structure *structure)
{
    put_text(walk, "structure", structure->label);
    put_text(walk, "  kind", structure->kind);
    put_texts(walk, "  dep", structure->deps.items, structure->deps.count);
    put_texts(walk, "  src", structure->srcs, structure->src_count);
    for (size_t i = 0; i < structure->unit_count; i++) {
        walk_unit(walk, &structure->units[i]);
    }
}

static bool walked(struct arena *arena, const char *tests, struct failure *failure, struct text *text)
{
    struct structure_set set;
    struct walk walk = {{0}, arena, failure};
    buffer_start(&walk.out, arena);
    if (!structure_load_directory(arena, directory_join(arena, tests, text_of("structure_keep/tree")), &set, failure)) {
        return false;
    }
    for (size_t i = 0; i < set.count; i++) {
        walk_structure(&walk, &set.items[i]);
    }
    *text = buffer_text(&walk.out);
    return true;
}

static bool closed_after(struct arena *arena, const char *tests, const char *tree, bool loads)
{
    struct structure_set set;
    struct failure failure;
    size_t open = arena_fenced_bytes();
    size_t opened = arena_fenced_blocks();
    failure_clear(&failure);
    bool loaded = structure_load_directory(arena, directory_join(arena, tests, text_of(tree)), &set, &failure);
    bool fenced = arena_fenced_blocks() - opened >= 2;
    return fenced && loaded == loads && arena_fenced_bytes() == open;
}

static int check(const char *name, bool right)
{
    printf("%s - %s\n", right ? "ok" : "not ok", name);
    return right ? 0 : 1;
}

static bool walks_back(struct arena *arena, const char *tests)
{
    struct failure failure;
    struct text expected = {"", 0};
    struct text actual = {"", 0};
    failure_clear(&failure);
    bool loaded = walked(arena, tests, &failure, &actual) &&
                  file_read(arena, directory_join(arena, tests, text_of("structure_keep/walk.txt")), &expected, &failure);
    bool same = loaded && text_equal(actual, expected);
    if (!same) {
        fwrite(failure.raised ? failure.message.bytes : actual.bytes, 1, failure.raised ? failure.message.length : actual.length, stdout);
    }
    return same;
}

int main(int argc, char **argv)
{
    struct arena arena;
    int failed = 0;
    if (argc != 2) {
        return check("the directory of the tests is the one argument", false);
    }
    arena_open(&arena);
    failed += check("every kept structure field reads back after the files' arenas are fenced", walks_back(&arena, argv[1]));
    failed += check("a load parses each file in a fenced arena and closes it", closed_after(&arena, argv[1], "structure_keep/tree", true));
    failed += check("a load that fails also parses each file in a fenced arena and closes it",
                    closed_after(&arena, argv[1], "structure_keep/broken", false));
    failed += check("no fenced arena is open after the loads", arena_fenced_bytes() == 0);
    arena_close(&arena);
    return failed == 0 ? 0 : 1;
}
