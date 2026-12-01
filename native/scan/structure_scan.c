#include "structure.h"

#include "pyrepr.h"
#include "tool.h"

#include <string.h>

static const char *const modes[] = {"unit", "combine"};

static bool (*const readers[])(struct work work, int argument_count, char **arguments) = {structure_unit, structure_combine};

static bool fail_mode(struct work work, const char *problem, struct text detail)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "structure_scan.py: error: ");
    buffer_add_string(&message, problem);
    buffer_add_text(&message, detail);
    return work_fail(work, "UsageError", &message);
}

static bool fail_choice(struct work work, const char *mode)
{
    struct buffer choice;
    buffer_start(&choice, work.arena);
    pyrepr_text(&choice, text_of(mode));
    buffer_add_string(&choice, " (choose from unit, combine)");
    return fail_mode(work, "argument mode: invalid choice: ", buffer_text(&choice));
}

static bool run_mode(struct work work, int argument_count, char **arguments)
{
    int words = find_separator(argument_count, arguments);
    int first = arguments_first_word(words, arguments);
    if (first == words) {
        return fail_mode(work, "the following arguments are required: mode", text_of(""));
    }
    for (size_t i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        if (strcmp(arguments[first], modes[i]) == 0) {
            return first == 0 ? readers[i](work, argument_count - 1, arguments + 1)
                              : fail_mode(work, "unrecognized arguments: ", text_of(arguments[0]));
        }
    }
    return fail_choice(work, arguments[first]);
}

static bool is_caught(const struct failure *failure)
{
    static const char *const kinds[] = {"ScanError",         "KeyError",           "FileNotFoundError", "PermissionError",
                                        "IsADirectoryError", "NotADirectoryError", "FileExistsError",   "OSError"};
    for (size_t i = 0; i < sizeof kinds / sizeof kinds[0]; i++) {
        if (strcmp(failure->kind, kinds[i]) == 0) {
            return true;
        }
    }
    return tool_is_value_error(failure);
}

static void explain(struct work work)
{
    struct buffer message;
    struct failure problem = *work.failure;
    if (!is_caught(&problem)) {
        return;
    }
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "structure_scan: ");
    buffer_add_string(&message, problem.kind);
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, problem.message);
    failure_clear(work.failure);
    work_fail(work, "SystemExit", &message);
}

enum tool_exit structure_scan_main(struct work work, int argument_count, char **arguments)
{
    if (run_mode(work, argument_count, arguments)) {
        return TOOL_DONE;
    }
    explain(work);
    tool_report(work.failure);
    return TOOL_FAILED;
}
