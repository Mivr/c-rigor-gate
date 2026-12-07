#include "mutate_tool.h"

#include "collect.h"
#include "collect_perf.h"
#include "compile_commands.h"
#include "compile_header.h"
#include "header_merge.h"
#include "json_files.h"
#include "linkrun_batch.h"
#include "report.h"
#include "test_run.h"
#include "tool_error.h"

#include <string.h>

enum { FIRST_OPTION, SECOND_OPTION };

typedef int command_runner(struct work work, struct arguments arguments, const struct list *command);

struct tool_command {
    const char *name;
    bool has_command;
    command_runner *run;
};

static const struct option_spec hash_specs[] = {{"--obj", OPTION_VALUE, 1, true}, {"--out", OPTION_VALUE, 1, true}};
static const struct option_spec collect_specs[] = {{"--manifest", OPTION_VALUE, 1, true}, {"--out", OPTION_VALUE, 1, true}};
static const struct option_spec linkrun_specs[] = {{"--out", OPTION_VALUE, 1, true}};

static const struct option_parser hash_parser = {"tool.py", "usage: tool.py [-h] --obj OBJ --out OUT\n", hash_specs, 2};
static const struct option_parser collect_parser = {"tool.py", "usage: tool.py [-h] --manifest MANIFEST --out OUT\n", collect_specs, 2};
static const struct option_parser linkrun_parser = {"tool.py", "usage: tool.py [-h] --out OUT\n", linkrun_specs, 1};

static int usage_exit(enum options_outcome outcome)
{
    return outcome == OPTIONS_HELP ? TOOL_DONE : TOOL_USAGE;
}

static int run_hash(struct work work, struct arguments arguments, const struct list *command)
{
    (void)command;
    struct options options = {.arena = work.arena};
    enum options_outcome outcome = options_parse(&hash_parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return usage_exit(outcome);
    }
    const struct json_value *record = json_file_hash(work, options_last(&options, FIRST_OPTION));
    if (record != NULL) {
        json_file_write(work, options_last(&options, SECOND_OPTION), record);
    }
    return tool_error_report(work.arena, work.failure);
}

typedef bool report_writer(struct work work, const char *manifest_path, const char *out);

static int run_report(struct work work, struct arguments arguments, report_writer *write_report)
{
    struct options options = {.arena = work.arena};
    enum options_outcome outcome = options_parse(&collect_parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return usage_exit(outcome);
    }
    write_report(work, options_last(&options, FIRST_OPTION), options_last(&options, SECOND_OPTION));
    return tool_error_report(work.arena, work.failure);
}

static int run_collect(struct work work, struct arguments arguments, const struct list *command)
{
    (void)command;
    return run_report(work, arguments, collect_report);
}

static int run_collect_perf(struct work work, struct arguments arguments, const struct list *command)
{
    (void)command;
    return run_report(work, arguments, collect_perf);
}

static int run_linkrun(struct work work, struct arguments arguments, const struct list *command)
{
    struct options options = {.arena = work.arena};
    enum options_outcome outcome = options_parse(&linkrun_parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return usage_exit(outcome);
    }
    struct test_run run = {.command = command, .limit = test_run_longest, .kept = work.arena};
    if (test_run(work, &run)) {
        json_file_write(work, options_last(&options, FIRST_OPTION), test_run_record(&run));
    }
    return tool_error_report(work.arena, work.failure);
}

static int run_linkrun_batch(struct work work, struct arguments arguments, const struct list *command)
{
    linkrun_batch(work, arguments, command);
    return tool_error_report(work.arena, work.failure);
}

static const struct tool_command commands[] = {
    {"compile", true, compile_one_run}, {"compile-batch", true, compile_batch_run},   {"hash", false, run_hash},
    {"linkrun", true, run_linkrun},     {"linkrun-batch", true, run_linkrun_batch}, {"collect", false, run_collect},
    {"collect-perf", false, run_collect_perf}, {"header-merge", true, header_merge_run}, {"compile-header", true, compile_header_run},
};

static bool prepare(struct work work, const struct tool_command *tool, struct arguments *arguments, struct list *command)
{
    if (!tool->has_command || tool_split_command(work.arena, arguments, command)) {
        return true;
    }
    return tool_exit_literal(work, "tool.py: missing `--` and a command");
}

int mutate_tool_run(struct arena *arena, struct arguments arguments)
{
    struct failure failure;
    failure_clear(&failure);
    struct work work = {arena, &failure};
    struct arguments rest = {arguments.items + 1, arguments.count - 1};
    struct list command = {NULL, 0, 0};
    for (size_t i = 0; arguments.count > 0 && i < sizeof commands / sizeof commands[0]; i++) {
        if (strcmp(arguments.items[0], commands[i].name) == 0) {
            return prepare(work, &commands[i], &rest, &command) ? commands[i].run(work, rest, &command) : tool_error_report(arena, &failure);
        }
    }
    tool_exit_literal(work, "usage: tool.py {compile|compile-batch|hash|linkrun|linkrun-batch|collect} ...");
    return tool_error_report(arena, &failure);
}
