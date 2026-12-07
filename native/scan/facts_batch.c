#include "arguments.h"
#include "file_io.h"
#include "json_read.h"
#include "tool.h"

#include <string.h>

enum batch_option {
    SCANNER,
    SYSTEM_ROOT,
    VENDOR_MARKER,
    GATE_MARKER,
    PRODUCT_CELL,
    PRODUCT_ROOT,
    COMMANDS,
    BATCH_UNIT,
    OPTION_COUNT
};

enum { UNIT_VALUES = 4, UNIT_NAME = 0, UNIT_FIRST = 1, UNIT_INERT = 2, UNIT_OBJECT = 3 };

static const struct option option_table[OPTION_COUNT] = {
    [SCANNER] = {"--cscan", 1, true, {NULL, 0, 0}},
    [SYSTEM_ROOT] = {"--system-root", 1, false, {NULL, 0, 0}},
    [VENDOR_MARKER] = {"--vendor-marker", 1, false, {NULL, 0, 0}},
    [GATE_MARKER] = {"--gate-marker", 1, false, {NULL, 0, 0}},
    [PRODUCT_CELL] = {"--product-cell", 1, true, {NULL, 0, 0}},
    [PRODUCT_ROOT] = {"--product-root", 1, true, {NULL, 0, 0}},
    [COMMANDS] = {"--commands", 1, true, {NULL, 0, 0}},
    [BATCH_UNIT] = {"--unit", UNIT_VALUES, false, {NULL, 0, 0}},
};

struct batch {
    struct work work;
    struct option options[OPTION_COUNT];
    const struct json_value *commands;
    size_t unit_count;
};

static struct text unit_value(const struct batch *batch, size_t unit, size_t field)
{
    return list_text(&batch->options[BATCH_UNIT].values, unit * UNIT_VALUES + field);
}

static void add_text(struct arena *arena, struct list *words, struct text word)
{
    char **slot = list_add(arena, words, sizeof *slot);
    *slot = arena_copy(arena, word.bytes, word.length);
}

static void add_literal(struct arena *arena, struct list *words, const char *word)
{
    add_text(arena, words, text_of(word));
}

static bool read_commands(struct batch *batch)
{
    struct work work = batch->work;
    struct text bytes;
    struct json_value *document = NULL;
    if (!file_read(work.arena, option_string(&batch->options[COMMANDS]), &bytes, work.failure) ||
        !json_parse(work.arena, bytes, &document, work.failure)) {
        return tool_exit_with(work, "facts_batch: ");
    }
    batch->commands = document;
    batch->unit_count = batch->options[BATCH_UNIT].values.count / UNIT_VALUES;
    bool matched = document->kind == JSON_OBJECT && document->count == batch->unit_count;
    return matched || work_fail_literal(work, "SystemExit", "facts_batch: the compile commands are not one for each unit");
}

static const struct json_value *command_of(const struct batch *batch, size_t unit)
{
    const struct json_value *command = json_get(batch->commands, unit_value(batch, unit, UNIT_NAME));
    return command != NULL && json_is_string_list(command) && command->count > 0 ? command : NULL;
}

static bool named_once(const struct batch *batch, size_t unit)
{
    struct text name = unit_value(batch, unit, UNIT_NAME);
    for (size_t i = 0; i < unit; i++) {
        if (text_equal(name, unit_value(batch, i, UNIT_NAME))) {
            return false;
        }
    }
    return true;
}

static bool check_units(const struct batch *batch)
{
    for (size_t i = 0; i < batch->unit_count; i++) {
        if (named_once(batch, i) && command_of(batch, i) != NULL) {
            continue;
        }
        struct buffer message;
        buffer_start(&message, batch->work.arena);
        buffer_add_string(&message, "facts_batch: the unit ");
        buffer_add_text(&message, unit_value(batch, i, UNIT_NAME));
        buffer_add_string(&message, " is named twice, or has no compile command as a list of words");
        return work_fail(batch->work, "SystemExit", &message);
    }
    return true;
}

static bool add_command(struct work work, struct list *words, const struct json_value *command)
{
    for (size_t i = 0; i < command->count; i++) {
        struct text word = command->items[i]->string;
        if (word.length > 0 && memchr(word.bytes, '\0', word.length) != NULL) {
            return work_fail_literal(work, "SystemExit", "facts_batch: a compile command has a NUL byte");
        }
        add_text(work.arena, words, word);
    }
    return true;
}

static void add_passed(const struct batch *batch, struct arena *arena, struct list *words)
{
    for (size_t option = SCANNER; option < COMMANDS; option++) {
        const struct list *values = &batch->options[option].values;
        for (size_t i = 0; i < values->count; i++) {
            add_literal(arena, words, batch->options[option].name);
            add_text(arena, words, list_text(values, i));
        }
    }
}

static enum tool_exit inert_unit(const struct batch *batch, struct work work, size_t unit)
{
    struct list words = {NULL, 0, 0};
    add_passed(batch, work.arena, &words);
    add_literal(work.arena, &words, "--first-run");
    add_text(work.arena, &words, unit_value(batch, unit, UNIT_FIRST));
    add_literal(work.arena, &words, "--out");
    add_text(work.arena, &words, unit_value(batch, unit, UNIT_INERT));
    add_literal(work.arena, &words, "--");
    if (!add_command(work, &words, command_of(batch, unit))) {
        return tool_report(work.failure);
    }
    return facts_inert_main(work, (int)words.count, words.items);
}

static enum tool_exit inert_units(const struct batch *batch)
{
    for (size_t i = 0; i < batch->unit_count; i++) {
        struct arena arena;
        arena_open(&arena);
        struct work work = {&arena, batch->work.failure};
        enum tool_exit code = inert_unit(batch, work, i);
        arena_close(&arena);
        if (code != TOOL_DONE) {
            return code;
        }
    }
    return TOOL_DONE;
}

static void add_unit_words(const struct batch *batch, struct list *words, size_t unit)
{
    struct arena *arena = batch->work.arena;
    add_literal(arena, words, "--unit");
    add_text(arena, words, unit_value(batch, unit, UNIT_NAME));
    add_text(arena, words, unit_value(batch, unit, UNIT_FIRST));
    add_text(arena, words, unit_value(batch, unit, UNIT_OBJECT));
    add_literal(arena, words, "--inert");
    add_text(arena, words, unit_value(batch, unit, UNIT_NAME));
    add_text(arena, words, unit_value(batch, unit, UNIT_INERT));
}

static enum tool_exit scan_units(const struct batch *batch, int count, char **scanner_words)
{
    struct list words = {NULL, 0, 0};
    for (int i = 0; i < count; i++) {
        add_literal(batch->work.arena, &words, scanner_words[i]);
    }
    for (size_t i = 0; i < batch->unit_count; i++) {
        add_unit_words(batch, &words, i);
    }
    return cscan_main(batch->work, (int)words.count, words.items);
}

enum tool_exit facts_batch_main(struct work work, int argument_count, char **arguments)
{
    int separator = find_separator(argument_count, arguments);
    struct batch *batch = arena_allocate(work.arena, sizeof *batch);
    memset(batch, 0, sizeof *batch);
    memcpy(batch->options, option_table, sizeof option_table);
    batch->work = work;
    struct argument_parser parser = {"facts_batch", batch->options, OPTION_COUNT, NULL, {NULL, 0, 0}, NULL};
    bool ready = (separator + 1 < argument_count ||
                  work_fail_literal(work, "SystemExit", "facts_batch: no scanner words after --")) &&
                 arguments_parse(work, &parser, separator, arguments) && read_commands(batch) && check_units(batch);
    if (!ready) {
        return tool_report(work.failure);
    }
    enum tool_exit code = inert_units(batch);
    return code != TOOL_DONE ? code : scan_units(batch, argument_count - separator - 1, arguments + separator + 1);
}
