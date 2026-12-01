#include "report.h"

#include "native_text.h"

#include <string.h>

static const char refusal_kind[] = "BuildError";

bool report_as_refusal(struct failure *failure)
{
    failure->kind = refusal_kind;
    return false;
}

bool report_refuse(struct failure *failure, const struct buffer *message)
{
    return failure_raise(failure, refusal_kind, buffer_text(message));
}

static void add_exception(struct buffer *line, const struct failure *failure)
{
    buffer_add_string(line, strcmp(failure->kind, "JSONDecodeError") == 0 ? "json.decoder." : "");
    buffer_add_string(line, failure->kind);
    buffer_add_string(line, failure->message.length > 0 ? ": " : "");
}

int report_failure(struct arena *arena, const char *program, const struct failure *failure)
{
    if (!failure->raised) {
        return TOOL_DONE;
    }
    struct buffer line;
    buffer_start(&line, arena);
    if (strcmp(failure->kind, refusal_kind) == 0) {
        buffer_add_string(&line, program);
        buffer_add_string(&line, ": error: ");
    } else {
        add_exception(&line, failure);
    }
    buffer_add_text(&line, failure->message);
    buffer_add_byte(&line, '\n');
    native_text_print_error(arena, buffer_text(&line));
    return TOOL_FAILED;
}
