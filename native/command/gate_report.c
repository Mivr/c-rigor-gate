#include "gate_report.h"

#include "cli.h"
#include "file_io.h"
#include "json_write.h"

#include <stdio.h>

void gate_report_start(struct command *command, const char *gate, const char *out)
{
    command->result_gate = gate;
    command->result_path = out;
    result_start(command_arena(command), command->context.result, text_of(gate));
}

static bool write_result(const struct command *command)
{
    struct text bytes;
    const char *out = command->result_path;
    return out == NULL || out[0] == '\0' ||
           (result_bytes(command_arena(command), command->context.result, &bytes, command_failure(command)) &&
            file_write_atomic(command_arena(command), out, bytes, command_failure(command)));
}

static bool print_summary(struct command *command)
{
    const struct gate_result *result = command->context.result;
    struct buffer line;
    command_message(command, &line);
    buffer_add_text(&line, result->gate);
    buffer_add_string(&line, result_passes(result) ? ": PASS (" : ": FAIL (");
    buffer_add_unsigned(&line, result->findings->count);
    buffer_add_string(&line, " findings)");
    return command_print(command, &line);
}

static bool print_findings(struct command *command)
{
    struct json_value *sorted = NULL;
    struct failure *failure = command_failure(command);
    if (!result_sort_findings(command_arena(command), command->context.result->findings, &sorted, failure)) {
        return false;
    }
    for (size_t i = 0; i < sorted->count; i++) {
        buffer_add_string(&command->out, "  ");
        if (!json_write_canonical(&command->out, sorted->items[i], failure)) {
            return false;
        }
        buffer_add_byte(&command->out, '\n');
    }
    return true;
}

bool gate_report_finish(struct command *command, int *exit_code)
{
    *exit_code = result_passes(command->context.result) ? EXIT_PASS : EXIT_FAIL;
    return write_result(command) && print_summary(command) && print_findings(command);
}

bool gate_report_finish_below(struct command *command, struct text output, int *exit_code)
{
    if (!gate_report_finish(command, exit_code)) {
        return false;
    }
    struct text summary = buffer_text(&command->out);
    fwrite(summary.bytes, 1, summary.length, stderr);
    buffer_start(&command->out, command_arena(command));
    buffer_add(&command->out, "", 0);
    buffer_add_text(&command->out, output);
    return true;
}
