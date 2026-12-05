#include "tool.h"

#include "utf8.h"

#include <stdio.h>
#include <string.h>

struct tool {
    const char *name;
    enum tool_exit (*run)(struct work work, int argument_count, char **arguments);
};

static const struct tool tools[] = {
    {"cscan", cscan_main},
    {"facts_modes", facts_modes_main},
    {"facts_inert", facts_inert_main},
    {"tp_facts", tp_facts_main},
    {"structure_scan", structure_scan_main},
    {"catalog_scan", catalog_scan_main},
    {"catalog_confirm", catalog_confirm_main},
    {"catalog_lock", catalog_lock_main},
};

static const struct tool *find_tool(const char *name)
{
    for (size_t i = 0; i < sizeof tools / sizeof tools[0]; i++) {
        if (strcmp(tools[i].name, name) == 0) {
            return &tools[i];
        }
    }
    return NULL;
}

static bool are_readable(struct work work, int argument_count, char **arguments)
{
    for (int i = 0; i < argument_count; i++) {
        struct utf8_problem problem;
        if (utf8_find_problem(text_of(arguments[i]), &problem)) {
            return work_fail_literal(work, "UsageError", "rigor-scan: an argument is not UTF-8");
        }
    }
    return true;
}

static int run(const struct tool *tool, struct work work, int argument_count, char **arguments)
{
    bool readable = are_readable(work, argument_count, arguments);
    return (int)(readable ? tool->run(work, argument_count, arguments) : tool_report(work.failure));
}

int main(int argument_count, char **arguments)
{
    const struct tool *tool = argument_count < 2 ? NULL : find_tool(arguments[1]);
    if (tool == NULL) {
        fputs("usage: rigor-scan (cscan | facts_modes | facts_inert | tp_facts | structure_scan | catalog_scan | catalog_confirm\n"
              "                  | catalog_lock) ARGUMENT...\n",
              stderr);
        return TOOL_MISUSED;
    }
    struct arena arena;
    struct failure failure;
    arena_open(&arena);
    failure_clear(&failure);
    struct work work = {&arena, &failure};
    int code = run(tool, work, argument_count - 2, arguments + 2);
    arena_close(&arena);
    return code;
}
