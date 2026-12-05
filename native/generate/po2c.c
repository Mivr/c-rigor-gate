#include "po2c.h"

#include "c_names.h"
#include "file_io.h"
#include "native_text.h"
#include "output_file.h"
#include "po_error.h"
#include "po_render.h"
#include "product_root.h"
#include "pytext.h"
#include "report.h"

#include <string.h>

enum option_index {
    OPTION_CSCAN,
    OPTION_PRODUCT_CELL,
    OPTION_PRODUCT_ROOT,
    OPTION_SYMBOL,
    OPTION_LANGS,
    OPTION_SOURCE_LANG,
    OPTION_HEADER,
    OPTION_RUNTIME_HEADER,
    OPTION_POT,
    OPTION_PO,
    OPTION_NAME,
    OPTION_OUT_H,
    OPTION_OUT_C
};

static const struct option_spec option_specs[] = {
    {"--cscan", OPTION_VALUE, 1, true},        {"--product-cell", OPTION_VALUE, 1, true}, {"--product-root", OPTION_VALUE, 1, true},
    {"--symbol", OPTION_VALUE, 1, true},       {"--langs", OPTION_VALUE, 1, true},        {"--source-lang", OPTION_VALUE, 1, true},
    {"--header", OPTION_VALUE, 1, true},       {"--runtime-header", OPTION_VALUE, 1, true}, {"--pot", OPTION_VALUE, 1, false},
    {"--po", OPTION_GROUP, 2, false},          {"--name", OPTION_GROUP, 2, false},        {"--out-h", OPTION_VALUE, 1, true},
    {"--out-c", OPTION_VALUE, 1, true},
};

static const struct option_parser parser = {
    "po2c",
    "usage: po2c [-h] --cscan CSCAN --product-cell PRODUCT_CELL --product-root\n"
    "            PRODUCT_ROOT --symbol SYMBOL --langs LANGS --source-lang\n"
    "            SOURCE_LANG --header HEADER --runtime-header RUNTIME_HEADER\n"
    "            [--pot POT] [--po LANG FILE] [--name MSGID WORDS] --out-h OUT_H\n"
    "            --out-c OUT_C\n",
    option_specs, sizeof option_specs / sizeof option_specs[0]};

struct po2c {
    const struct options *options;
    struct product_root root;
    struct po_catalog catalog;
};

static struct text option_text(const struct po2c *po2c, enum option_index option)
{
    return native_text_decode(po2c->catalog.work.arena, options_last(po2c->options, option));
}

static bool check_include_paths(const struct po2c *po2c)
{
    static const enum option_index includes[] = {OPTION_HEADER, OPTION_RUNTIME_HEADER};
    for (size_t i = 0; i < sizeof includes / sizeof includes[0]; i++) {
        struct text path = option_text(po2c, includes[i]);
        if (!c_name_is_plain_include(path)) {
            struct buffer message;
            buffer_start(&message, po2c->catalog.work.arena);
            po_show(&message, path);
            buffer_add_string(&message, " is not a plain include path");
            return report_refuse(po2c->catalog.work.failure, &message);
        }
    }
    return true;
}

static bool open_root(struct po2c *po2c)
{
    struct work work = po2c->catalog.work;
    po2c->root.cell = option_text(po2c, OPTION_PRODUCT_CELL);
    return product_root_open(work, option_text(po2c, OPTION_PRODUCT_ROOT), text_of(""), &po2c->root) || report_as_refusal(work.failure);
}

static bool read_file(const struct po2c *po2c, const char *path, struct po_file *file)
{
    struct work work = po2c->catalog.work;
    file->name = native_text_decode(work.arena, path);
    if (product_root_holds(&po2c->root, file->name) && !product_root_relative(work, &po2c->root, file->name, &file->name)) {
        return report_as_refusal(work.failure);
    }
    int problem = file_try_read(work.arena, path, &file->data);
    if (problem == 0) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_text(&message, file->name);
    buffer_add_string(&message, ": cannot read: ");
    buffer_add_string(&message, strerror(problem));
    return report_refuse(work.failure, &message);
}

static struct po_language *language_named(struct po_catalog *catalog, struct json_value *positions, struct text name)
{
    struct arena *arena = catalog->work.arena;
    const struct json_value *position = json_get(positions, name);
    if (position != NULL) {
        struct po_language *translations = catalog->translations.items;
        return &translations[position->integer];
    }
    json_put(arena, positions, name, json_integer(arena, (long long)catalog->translations.count));
    struct po_language *added = list_add(arena, &catalog->translations, sizeof *added);
    added->name = name;
    return added;
}

static bool read_translations(struct po2c *po2c)
{
    struct arena *arena = po2c->catalog.work.arena;
    struct json_value *positions = json_new(arena, JSON_OBJECT);
    for (size_t i = 0; i < po2c->options->count; i++) {
        const struct option_use *use = &po2c->options->uses[i];
        if (use->option != OPTION_PO) {
            continue;
        }
        struct po_language *language = language_named(&po2c->catalog, positions, native_text_decode(arena, use->values[0]));
        struct po_file *file = list_add(arena, &language->files, sizeof *file);
        if (!read_file(po2c, use->values[1], file)) {
            return false;
        }
    }
    return true;
}

static bool read_pots(struct po2c *po2c)
{
    struct arena *arena = po2c->catalog.work.arena;
    for (size_t i = 0; i < po2c->options->count; i++) {
        const struct option_use *use = &po2c->options->uses[i];
        if (use->option == OPTION_NAME) {
            struct po_name_override *override = list_add(arena, &po2c->catalog.overrides, sizeof *override);
            override->msgid = native_text_decode(arena, use->values[0]);
            override->words = native_text_decode(arena, use->values[1]);
        }
        struct po_file *pot = use->option == OPTION_POT ? list_add(arena, &po2c->catalog.pots, sizeof *pot) : NULL;
        if (pot != NULL && !read_file(po2c, use->values[0], pot)) {
            return false;
        }
    }
    return true;
}

static void generate(struct po2c *po2c)
{
    struct po_catalog *catalog = &po2c->catalog;
    catalog->symbol = option_text(po2c, OPTION_SYMBOL);
    catalog->source_language = option_text(po2c, OPTION_SOURCE_LANG);
    catalog->languages = pytext_split_on(catalog->work.arena, option_text(po2c, OPTION_LANGS), ',');
    if (!check_include_paths(po2c) || !open_root(po2c) || !read_translations(po2c) || !read_pots(po2c) || !po_catalog_build(catalog)) {
        return;
    }
    struct text header = po_render_header(catalog, option_text(po2c, OPTION_RUNTIME_HEADER));
    struct text source = po_render_source(catalog, option_text(po2c, OPTION_HEADER));
    struct work work = catalog->work;
    if (output_file_write_ascii(work.arena, options_last(po2c->options, OPTION_OUT_H), header, work.failure)) {
        output_file_write_ascii(work.arena, options_last(po2c->options, OPTION_OUT_C), source, work.failure);
    }
}

int po2c_run(struct arena *arena, struct arguments arguments)
{
    struct options options = {.arena = arena};
    enum options_outcome outcome = options_parse(&parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return outcome == OPTIONS_HELP ? TOOL_DONE : TOOL_USAGE;
    }
    struct failure failure;
    failure_clear(&failure);
    struct po2c po2c = {.options = &options, .catalog = {.work = {arena, &failure}}};
    generate(&po2c);
    return report_failure(arena, parser.program, &failure);
}
