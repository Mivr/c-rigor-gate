#include "tool_error.h"

#include "native_text.h"
#include "report.h"

#include <string.h>

static const char exit_kind[] = "SystemExit";
static const char farm_kind[] = "FarmExit";

bool tool_exit(struct work work, const struct buffer *message)
{
    return !work.failure->raised && work_fail(work, exit_kind, message);
}

bool tool_exit_literal(struct work work, const char *message)
{
    return !work.failure->raised && work_fail_literal(work, exit_kind, message);
}

bool tool_exit_farm(struct work work, const char *message)
{
    return !work.failure->raised && work_fail_literal(work, farm_kind, message);
}

bool tool_exit_farm_message(struct work work, const struct buffer *message)
{
    return !work.failure->raised && work_fail(work, farm_kind, message);
}

bool tool_exit_status(struct work work, const char *before, int status)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, before);
    buffer_add_signed(&message, status);
    return tool_exit(work, &message);
}

int tool_error_report(struct arena *arena, const struct failure *failure)
{
    bool farm = failure->raised && strcmp(failure->kind, farm_kind) == 0;
    if (!failure->raised || (strcmp(failure->kind, exit_kind) != 0 && !farm)) {
        return report_failure(arena, "", failure);
    }
    struct buffer line;
    buffer_start(&line, arena);
    buffer_add_text(&line, failure->message);
    buffer_add_byte(&line, '\n');
    native_text_print_error(arena, buffer_text(&line));
    return farm ? TOOL_FARM : TOOL_FAILED;
}

bool tool_split_command(struct arena *arena, struct arguments *arguments, struct list *command)
{
    size_t split = 0;
    while (split < arguments->count && strcmp(arguments->items[split], "--") != 0) {
        split++;
    }
    for (size_t i = split + 1; i < arguments->count; i++) {
        list_add_text(arena, command, text_of(arguments->items[i]));
    }
    bool found = split < arguments->count;
    arguments->count = split;
    return found;
}
