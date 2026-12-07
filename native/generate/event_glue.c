#include "event_glue.h"

#include "c_names.h"
#include "glue_catalogs.h"
#include "glue_defined.h"
#include "glue_render.h"
#include "glue_state.h"
#include "glue_wiring.h"
#include "glue_words.h"
#include "native_text.h"
#include "output_file.h"
#include "report.h"

enum option_index {
    OPTION_MODULE,
    OPTION_PREFIX,
    OPTION_HEADER,
    OPTION_INCLUDE,
    OPTION_CATALOG,
    OPTION_STATE,
    OPTION_SCRATCH,
    OPTION_SLOT,
    OPTION_HANDLE,
    OPTION_SELECTOR,
    OPTION_READ,
    OPTION_OUT_H,
    OPTION_OUT_C
};

static const struct option_spec option_specs[] = {
    {"--module", OPTION_VALUE, 1, true},    {"--prefix", OPTION_VALUE, 1, true},  {"--header", OPTION_VALUE, 1, true},
    {"--include", OPTION_VALUE, 1, false},  {"--catalog", OPTION_VALUE, 1, true}, {"--state", OPTION_VALUE, 1, false},
    {"--scratch", OPTION_VALUE, 1, false},  {"--slot", OPTION_VALUE, 1, false},   {"--handle", OPTION_VALUE, 1, false},
    {"--selector", OPTION_VALUE, 1, false}, {"--read", OPTION_VALUE, 1, false},   {"--out-h", OPTION_VALUE, 1, true},
    {"--out-c", OPTION_VALUE, 1, true},
};

static const struct option_parser parser = {
    "event_glue",
    "usage: event_glue [-h] --module MODULE --prefix PREFIX --header HEADER\n"
    "                  [--include INCLUDE] --catalog CATALOG [--state STATE]\n"
    "                  [--scratch SCRATCH] [--slot SLOT] [--handle HANDLE]\n"
    "                  [--selector SELECTOR] [--read READ] --out-h OUT_H\n"
    "                  --out-c OUT_C\n",
    option_specs, sizeof option_specs / sizeof option_specs[0]};

typedef bool glue_step(struct glue_module *module, struct text spec);

static struct text option_text(const struct glue_module *module, const struct options *options, size_t option)
{
    const char *value = options_last(options, option);
    return value == NULL ? (struct text){0} : native_text_decode(module->work.arena, value);
}

static bool each_use(struct glue_module *module, const struct options *options, size_t option, glue_step *step)
{
    for (size_t i = 0; i < options->count; i++) {
        if (options->uses[i].option == option && !step(module, native_text_decode(module->work.arena, options->uses[i].values[0]))) {
            return false;
        }
    }
    return true;
}

static bool add_include(struct glue_module *module, struct text path)
{
    if (!c_name_is_plain_include(path) || path.bytes[0] == '/') {
        return glue_refuse(module, "include", path, "is not a plain include path");
    }
    list_add_text(module->work.arena, &module->includes, path);
    return true;
}

static bool read_catalogs(struct glue_module *module, const struct options *options)
{
    for (size_t i = 0; i < options->count; i++) {
        if (options->uses[i].option == OPTION_CATALOG && !glue_catalogs_read(module, options->uses[i].values[0])) {
            return false;
        }
    }
    return true;
}

static bool check_names(const struct glue_module *module)
{
    if (!glue_is_dotted(module->name)) {
        return glue_refuse(module, "module", module->name, "is not words of [a-z][a-z0-9_]* joined by dots");
    }
    if (!glue_is_word(module->prefix)) {
        return glue_refuse(module, "prefix", module->prefix, "is not a word of [a-z][a-z0-9_]*");
    }
    if (!c_name_is_plain_include(module->header) || module->header.bytes[0] == '/') {
        return glue_refuse(module, "header", module->header, "is not a plain include path");
    }
    if (module->state.length > 0 && !glue_state_type(module, "state", module->state)) {
        return false;
    }
    return module->scratch.length == 0 || glue_state_type(module, "scratch", module->scratch);
}

static bool check_open_words(const struct glue_module *module, const struct list *entries)
{
    const struct glue_slot *slots = module->slots.items;
    const struct glue_entry *const *items = entries->items;
    for (size_t i = 0; i < module->slots.count; i++) {
        for (size_t j = 0; slots[i].entry == NULL && j < entries->count; j++) {
            if (text_equal(slots[i].name, glue_entry_word(module, items[j]))) {
                return glue_refuse(module, "open slot", slots[i].name, "has the word of an entry of this module");
            }
        }
    }
    return true;
}

static bool check_words(const struct glue_module *module)
{
    struct list entries = {0};
    glue_used_entries(module, &entries);
    const struct glue_entry *const *items = entries.items;
    for (size_t i = 0; i < entries.count; i++) {
        for (size_t j = i + 1; j < entries.count; j++) {
            if (text_equal(glue_entry_word(module, items[i]), glue_entry_word(module, items[j]))) {
                return glue_refuse(module, "entry", items[j]->name, "has the same word in this module as another entry");
            }
        }
    }
    if (module->handlers.count == 0 && module->selectors.count == 0) {
        return glue_refuse(module, "module", module->name, "handles nothing and has no selector");
    }
    return check_open_words(module, &entries);
}

static bool check_slot_names(const struct glue_module *module)
{
    const struct glue_slot *slots = module->slots.items;
    for (size_t i = 0; i < module->slots.count; i++) {
        for (size_t j = i + 1; j < module->slots.count; j++) {
            if (text_equal(slots[i].name, slots[j].name)) {
                return glue_refuse(module, "slot", slots[j].name, "has the name of another slot");
            }
        }
    }
    return true;
}

static bool build(struct glue_module *module, const struct options *options)
{
    if (!check_names(module) || !each_use(module, options, OPTION_INCLUDE, add_include) || !read_catalogs(module, options)) {
        return false;
    }
    if (!each_use(module, options, OPTION_SLOT, glue_wiring_slot) || !check_slot_names(module)) {
        return false;
    }
    if (!each_use(module, options, OPTION_HANDLE, glue_wiring_handle) || !each_use(module, options, OPTION_SELECTOR, glue_state_selector)) {
        return false;
    }
    return each_use(module, options, OPTION_READ, glue_state_read) && check_words(module);
}

static void generate(struct glue_module *module, const struct options *options)
{
    module->name = option_text(module, options, OPTION_MODULE);
    module->prefix = option_text(module, options, OPTION_PREFIX);
    module->header = option_text(module, options, OPTION_HEADER);
    module->state = option_text(module, options, OPTION_STATE);
    module->scratch = option_text(module, options, OPTION_SCRATCH);
    if (!build(module, options)) {
        return;
    }
    struct arena *arena = module->work.arena;
    struct text source = glue_render_source(module);
    if (!glue_defined_once(module, source)) {
        return;
    }
    if (output_file_write(arena, options_last(options, OPTION_OUT_H), glue_render_header(module), module->work.failure)) {
        output_file_write(arena, options_last(options, OPTION_OUT_C), source, module->work.failure);
    }
}

int event_glue_run(struct arena *arena, struct arguments arguments)
{
    struct options options = {.arena = arena};
    enum options_outcome outcome = options_parse(&parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return outcome == OPTIONS_HELP ? TOOL_DONE : TOOL_USAGE;
    }
    struct failure failure;
    failure_clear(&failure);
    struct glue_module module = {.work = {arena, &failure}};
    generate(&module, &options);
    return report_failure(arena, parser.program, &failure);
}
