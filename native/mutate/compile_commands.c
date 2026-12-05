#include "compile_commands.h"

#include "compile_mutant.h"
#include "file_io.h"
#include "item_work.h"
#include "json_files.h"
#include "native_text.h"
#include "pyvalue.h"
#include "report.h"
#include "scratch.h"
#include "tool_error.h"

#include <string.h>

enum one_option { ONE_SPEC, ONE_SRC, ONE_SRC_OUT, ONE_OBJ, ONE_INFO, ONE_STRICT, ONE_LENIENT };
enum batch_option { BATCH_SPECS, BATCH_ITEM, BATCH_STRICT, BATCH_LENIENT };
enum item_value { ITEM_SRC, ITEM_ID, ITEM_OBJ, ITEM_INFO, ITEM_VALUES };

static const struct option_spec one_specs[] = {
    {"--spec", OPTION_VALUE, 1, true}, {"--src", OPTION_VALUE, 1, true},    {"--src-out", OPTION_VALUE, 1, true},  {"--obj", OPTION_VALUE, 1, true},
    {"--info", OPTION_VALUE, 1, true}, {"--strict", OPTION_FLAG, 0, false}, {"--lenient", OPTION_FLAG, 0, false},
};

static const struct option_parser one_parser = {"tool.py",
                                                "usage: tool.py [-h] --spec SPEC --src SRC --src-out SRC_OUT --obj OBJ --info\n"
                                                "               INFO [--strict] [--lenient]\n",
                                                one_specs, sizeof one_specs / sizeof one_specs[0]};

static const struct option_spec batch_specs[] = {
    {"--specs", OPTION_VALUE, 1, true},
    {"--item", OPTION_GROUP, ITEM_VALUES, false},
    {"--strict", OPTION_FLAG, 0, false},
    {"--lenient", OPTION_FLAG, 0, false},
};

static const struct option_parser batch_parser = {"tool.py",
                                                  "usage: tool.py [-h] --specs SPECS [--item SRC ID OBJ INFO] [--strict]\n"
                                                  "               [--lenient]\n",
                                                  batch_specs, sizeof batch_specs / sizeof batch_specs[0]};

struct batch {
    struct work work;
    struct compilation compilation;
    const struct json_value *specs;
};

static bool is_strict(const struct options *options, size_t strict, size_t lenient)
{
    bool found = false;
    for (size_t i = 0; i < options->count; i++) {
        size_t option = options->uses[i].option;
        found = option == strict || (found && option != lenient);
    }
    return found;
}

static int finish(struct work work)
{
    return tool_error_report(work.arena, work.failure);
}

int compile_one_run(struct work work, struct arguments arguments, const struct list *command)
{
    struct options options = {.arena = work.arena};
    enum options_outcome outcome = options_parse(&one_parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return outcome == OPTIONS_HELP ? TOOL_DONE : TOOL_USAGE;
    }
    struct compilation compilation = {.command = command, .strict = is_strict(&options, ONE_STRICT, ONE_LENIENT)};
    compilation.mutated_source = options_last(&options, ONE_SRC_OUT);
    compilation.object = options_last(&options, ONE_OBJ);
    compilation.record = options_last(&options, ONE_INFO);
    struct json_value *spec = NULL;
    if (file_read(work.arena, options_last(&options, ONE_SRC), &compilation.data, work.failure) &&
        json_file_read(work, options_last(&options, ONE_SPEC), &spec)) {
        compile_mutant(work, spec, &compilation);
    }
    return finish(work);
}

static bool read_specs(struct batch *batch, const char *path)
{
    struct work work = batch->work;
    struct json_value *contents = NULL;
    struct json_value *mutants = NULL;
    const struct json_value *items = NULL;
    if (!json_file_read(work, path, &contents) || !pyaccess_key(json_access(work), contents, "mutants", &mutants) ||
        !pyaccess_items(json_access(work), mutants, &items)) {
        return false;
    }
    struct json_value *specs = json_new(work.arena, JSON_OBJECT);
    for (size_t i = 0; i < items->count; i++) {
        struct json_value *identity = NULL;
        if (!pyaccess_key(json_access(work), items->items[i], "id", &identity) || !pyvalue_hashable(json_access(work), identity)) {
            return false;
        }
        if (identity->kind == JSON_STRING) {
            json_set(work.arena, specs, identity->string, items->items[i]);
        }
    }
    batch->specs = specs;
    return true;
}

static bool refuse_unknown(struct work work, struct text identity)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "tool.py: mutant ");
    buffer_add_text(&message, identity);
    buffer_add_string(&message, " is not in the batch specs");
    return tool_exit(work, &message);
}

static bool compile_item(struct work work, const struct batch *batch, char **values)
{
    struct text identity = native_text_decode(work.arena, values[ITEM_ID]);
    const struct json_value *spec = json_get(batch->specs, identity);
    if (spec == NULL) {
        return refuse_unknown(work, identity);
    }
    struct compilation compilation = batch->compilation;
    struct text scratch;
    if (!file_read(work.arena, values[ITEM_SRC], &compilation.data, work.failure) || !scratch_open(work, &scratch)) {
        return false;
    }
    const char *slash = strrchr(values[ITEM_SRC], '/');
    compilation.mutated_source = scratch_path(work.arena, scratch, slash == NULL ? values[ITEM_SRC] : slash + 1);
    compilation.object = values[ITEM_OBJ];
    compilation.record = values[ITEM_INFO];
    bool compiled = compile_mutant(work, spec, &compilation);
    bool closed = scratch_close(work, scratch);
    return compiled && closed;
}

static bool compile_own_item(const struct batch *batch, char **values)
{
    struct arena arena;
    bool done = compile_item(item_work_open(batch->work, &arena), batch, values);
    item_work_close(batch->work, &arena);
    return done;
}

int compile_batch_run(struct work work, struct arguments arguments, const struct list *command)
{
    struct options options = {.arena = work.arena};
    enum options_outcome outcome = options_parse(&batch_parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return outcome == OPTIONS_HELP ? TOOL_DONE : TOOL_USAGE;
    }
    struct batch batch = {.work = work, .compilation = {.command = command}};
    batch.compilation.strict = is_strict(&options, BATCH_STRICT, BATCH_LENIENT);
    bool done = read_specs(&batch, options_last(&options, BATCH_SPECS));
    for (size_t i = 0; done && i < options.count; i++) {
        done = options.uses[i].option != BATCH_ITEM || compile_own_item(&batch, options.uses[i].values);
    }
    return finish(work);
}
