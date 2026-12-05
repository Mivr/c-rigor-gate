#include "decoupling_config.h"

#include "directory.h"
#include "file_io.h"
#include "layering.h"
#include "layout_text.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "toml_file.h"

#include <stdlib.h>
#include <string.h>

struct list_place {
    enum decoupling_key key;
    const char *table;
    const char *name;
    const char *where;
};

struct config_reader {
    struct arena *arena;
    struct failure *failure;
    struct decoupling_config *config;
    const struct json_value *document;
    struct regex pattern;
    struct regex symbol;
    const struct layer **layers;
    size_t layer_count;
    struct text_list testkit;
};

static const char *const top_keys[] = {"modules", "contract", "tests"};
static const char *const module_keys[] = {"contract", "component", "composition", "fake", "frozen"};
static const char *const contract_keys[] = {"may_use", "allow"};
static const char *const test_keys[] = {"integration", "simulation"};
static const char *const default_allow[] = {"memcpy", "memset", "memcmp"};

static const struct list_place places[] = {
    {DECOUPLING_CONTRACT, "modules", "contract", "[modules] contract"},
    {DECOUPLING_COMPONENT, "modules", "component", "[modules] component"},
    {DECOUPLING_COMPOSITION, "modules", "composition", "[modules] composition"},
    {DECOUPLING_FAKE, "modules", "fake", "[modules] fake"},
    {DECOUPLING_FROZEN, "modules", "frozen", "[modules] frozen"},
    {DECOUPLING_INTEGRATION, "tests", "integration", "[tests] integration"},
    {DECOUPLING_SIMULATION, "tests", "simulation", "[tests] simulation"},
    {DECOUPLING_MAY_USE, "contract", "may_use", "[contract] may_use"},
};

static void start_why(const struct config_reader *reader, struct buffer *why)
{
    buffer_start(why, reader->arena);
    buffer_add_string(why, "decoupling: ");
}

static bool fail(const struct config_reader *reader, const struct buffer *why)
{
    return failure_raise(reader->failure, "InternalError", buffer_text(why));
}

static bool fail_where(const struct config_reader *reader, const char *where, const char *what)
{
    struct buffer why;
    start_why(reader, &why);
    buffer_add_string(&why, where);
    buffer_add_string(&why, what);
    return fail(reader, &why);
}

static bool check_table(const struct config_reader *reader, const char *name, struct name_list keys)
{
    const struct json_value *table = json_get_literal(reader->document, name);
    if (table == NULL || pycheck_only_keys(table, keys)) {
        return true;
    }
    struct buffer why;
    start_why(reader, &why);
    buffer_add_byte(&why, '[');
    buffer_add_string(&why, name);
    buffer_add_string(&why, "] may only contain ");
    pycheck_sorted_names(&why, keys);
    return fail(reader, &why);
}

static bool check_tables(const struct config_reader *reader)
{
    if (!pycheck_only_keys(reader->document, (struct name_list){top_keys, 3})) {
        return fail_where(reader, "top level may only contain [modules], [contract] and [tests]", "");
    }
    return check_table(reader, "modules", (struct name_list){module_keys, 5}) &&
           check_table(reader, "contract", (struct name_list){contract_keys, 2}) &&
           check_table(reader, "tests", (struct name_list){test_keys, 2});
}

static const struct json_value *list_of(const struct config_reader *reader, const char *table, const char *name)
{
    const struct json_value *found = json_get_literal(reader->document, table);
    return found == NULL ? NULL : json_get_literal(found, name);
}

static bool entries(const struct config_reader *reader, const char *where, const struct json_value *value, struct text_set *unique)
{
    if (!json_is_string_list(value)) {
        return fail_where(reader, where, " must be a list of strings");
    }
    struct text *names = arena_allocate(reader->arena, (value->count + 1) * sizeof *names);
    for (size_t i = 0; i < value->count; i++) {
        names[i] = value->items[i]->string;
    }
    return text_set_build(reader->arena, names, value->count, unique) || fail_where(reader, where, " has duplicates");
}

static int compare_layers(const void *left, const void *right)
{
    return text_compare((*(const struct layer *const *)left)->name, (*(const struct layer *const *)right)->name);
}

static int compare_layer_name(const void *key, const void *item)
{
    return text_compare(*(const struct text *)key, (*(const struct layer *const *)item)->name);
}

static void index_layers(struct config_reader *reader, const struct architecture *architecture)
{
    reader->layers = arena_allocate(reader->arena, (architecture->layer_count + 1) * sizeof *reader->layers);
    reader->layer_count = architecture->layer_count;
    reader->testkit = architecture->testkit;
    for (size_t i = 0; i < architecture->layer_count; i++) {
        reader->layers[i] = &architecture->layers[i];
    }
    qsort(reader->layers, reader->layer_count, sizeof *reader->layers, compare_layers);
}

static const struct layer *find_layer(const struct config_reader *reader, struct text name)
{
    const struct layer *const *found = reader->layer_count == 0 ? NULL : bsearch(&name, reader->layers, reader->layer_count,
                                                                                 sizeof *reader->layers, compare_layer_name);
    return found == NULL ? NULL : *found;
}

static void add_texts(struct buffer *found, const struct text_list *added)
{
    buffer_add(found, (const char *)added->items, added->count * sizeof *added->items);
}

static bool add_entry(const struct config_reader *reader, const char *where, const struct text *entry, struct buffer *found)
{
    const struct layer *layer = NULL;
    if (regex_fullmatch(&reader->pattern, *entry)) {
        buffer_add(found, (const char *)entry, sizeof *entry);
        return true;
    }
    layer = find_layer(reader, *entry);
    if (layer != NULL) {
        add_texts(found, &layer->modules);
        return true;
    }
    struct buffer why;
    start_why(reader, &why);
    buffer_add_string(&why, where);
    buffer_add_string(&why, ": ");
    pyrepr_text(&why, *entry);
    buffer_add_string(&why, " is neither a module pattern nor a layer of architecture.toml");
    return fail(reader, &why);
}

static bool read_patterns(const struct config_reader *reader, const struct list_place *place)
{
    const struct json_value *value = list_of(reader, place->table, place->name);
    struct text_set unique;
    struct buffer found;
    buffer_start(&found, reader->arena);
    if (value != NULL && !entries(reader, place->where, value, &unique)) {
        return false;
    }
    for (size_t i = 0; value != NULL && i < value->count; i++) {
        if (!add_entry(reader, place->where, &value->items[i]->string, &found)) {
            return false;
        }
    }
    if (place->key == DECOUPLING_FAKE) {
        add_texts(&found, &reader->testkit);
    }
    reader->config->patterns[place->key] = (struct text_list){(struct text *)(void *)found.bytes, found.length / sizeof(struct text)};
    return true;
}

static bool read_allow(const struct config_reader *reader)
{
    static const char where[] = "[contract] allow";
    const struct json_value *value = list_of(reader, "contract", "allow");
    if (value == NULL) {
        reader->config->allow = text_set_of_literals(reader->arena, default_allow, 3);
        return true;
    }
    if (!entries(reader, where, value, &reader->config->allow)) {
        return false;
    }
    for (size_t i = 0; i < value->count; i++) {
        if (!regex_fullmatch(&reader->symbol, value->items[i]->string)) {
            return fail_where(reader, where, " must be a list of symbol names");
        }
    }
    return true;
}

static bool read_document(const struct config_reader *reader)
{
    if (!check_tables(reader)) {
        return false;
    }
    for (size_t i = 0; i < sizeof places / sizeof places[0]; i++) {
        if (!read_patterns(reader, &places[i])) {
            return false;
        }
    }
    return read_allow(reader);
}

static bool read_architecture(struct config_reader *reader, const struct decoupling_files *files)
{
    struct layering_file file = {files->architecture, files->extra_frames};
    struct architecture *architecture = arena_allocate(reader->arena, sizeof *architecture);
    if (file.path == NULL) {
        return true;
    }
    if (!layering_load(reader->arena, file, architecture, reader->failure)) {
        return false;
    }
    index_layers(reader, architecture);
    return true;
}

bool decoupling_config_load(struct arena *arena, const struct decoupling_files *files, struct decoupling_config *config,
                            struct failure *failure)
{
    struct config_reader reader;
    struct json_value *document = NULL;
    struct toml_file file = {files->config, "decoupling", files->extra_frames};
    memset(&reader, 0, sizeof reader);
    memset(config, 0, sizeof *config);
    reader.arena = arena;
    reader.failure = failure;
    reader.config = config;
    config->declared = true;
    if (!regex_compile(arena, layering_module_pattern, &reader.pattern) || !regex_compile(arena, "[A-Za-z0-9_.$@]+", &reader.symbol) ||
        !read_architecture(&reader, files) || !toml_file_load(arena, &file, &document, failure)) {
        return false;
    }
    reader.document = document;
    return read_document(&reader);
}

bool decoupling_config_for_product(struct arena *arena, struct decoupling_product product, struct decoupling_config *config,
                                   struct failure *failure)
{
    struct text parent = layout_dirname(text_of(product.product_toml));
    const char *directory = arena_copy(arena, parent.bytes, parent.length);
    struct decoupling_files files = {directory_join(arena, directory, text_of("decoupling.toml")),
                                     directory_join(arena, directory, text_of("architecture.toml")), product.extra_frames};
    memset(config, 0, sizeof *config);
    if (!file_is_regular(files.config)) {
        return true;
    }
    files.architecture = file_is_regular(files.architecture) ? files.architecture : NULL;
    return decoupling_config_load(arena, &files, config, failure);
}

bool decoupling_is_in(const struct decoupling_config *config, enum decoupling_key key, struct text label)
{
    return layering_any(&config->patterns[key], label);
}

bool decoupling_freezes(const struct decoupling_config *config)
{
    return config->patterns[DECOUPLING_CONTRACT].count > 0 || config->patterns[DECOUPLING_FROZEN].count > 0;
}
