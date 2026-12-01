#define _POSIX_C_SOURCE 200809L

#include "command.h"

#include "cli.h"
#include "file_io.h"
#include "look.h"
#include "native_text.h"

#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum { EXIT_STDOUT_LOST = 120 };

struct arena *command_arena(const struct command *command)
{
    return command->context.arena;
}

struct failure *command_failure(const struct command *command)
{
    return command->context.failure;
}

const char *command_option(const struct command *command, size_t option)
{
    return options_last(&command->options, option);
}

const char *command_second_option(const struct command *command, size_t option)
{
    return options_last_values(&command->options, option)[1];
}

struct text command_option_text(const struct command *command, size_t option)
{
    return native_text_decode(command_arena(command), command_option(command, option));
}

void command_message(const struct command *command, struct buffer *message)
{
    buffer_start(message, command_arena(command));
}

bool command_refuse(struct command *command, const struct buffer *message)
{
    return judge_internal_error(&command->context, buffer_text(message));
}

bool command_print(struct command *command, const struct buffer *line)
{
    struct text encoded;
    if (!native_text_encode(command_arena(command), buffer_text(line), &encoded, command_failure(command))) {
        return false;
    }
    buffer_add_text(&command->out, encoded);
    buffer_add_byte(&command->out, '\n');
    return true;
}

bool command_print_path(struct command *command, const char *path)
{
    buffer_add_string(&command->out, path);
    buffer_add_byte(&command->out, '\n');
    return true;
}

static void report_failure(struct command *command)
{
    const struct failure *failure = command_failure(command);
    struct buffer line;
    command_message(command, &line);
    buffer_add_string(&line, "rigor: internal error: ");
    buffer_add_string(&line, failure->kind);
    buffer_add_string(&line, ": ");
    buffer_add_text(&line, failure->message);
    buffer_add_byte(&line, '\n');
    native_text_print_error(command_arena(command), buffer_text(&line));
}

static bool replace_result(struct command *command, struct failure *problem)
{
    if (command->result_gate == NULL) {
        return file_remove_if_present(command_arena(command), command->result_path, problem);
    }
    struct gate_result result;
    struct text bytes;
    result_start(command_arena(command), &result, text_of(command->result_gate));
    result_internal_error(command_arena(command), &result, command_failure(command));
    return result_bytes(command_arena(command), &result, &bytes, problem) &&
           file_write_atomic(command_arena(command), command->result_path, bytes, problem);
}

static int fail(struct command *command)
{
    report_failure(command);
    struct failure problem;
    failure_clear(&problem);
    if (command->result_path != NULL && command->result_path[0] != '\0' && !replace_result(command, &problem)) {
        struct buffer line;
        command_message(command, &line);
        buffer_add_string(&line, "rigor: could not update ");
        buffer_add_text(&line, native_text_decode(command_arena(command), command->result_path));
        buffer_add_string(&line, ": ");
        buffer_add_text(&line, problem.message);
        buffer_add_byte(&line, '\n');
        native_text_print_error(command_arena(command), buffer_text(&line));
    }
    return EXIT_ERROR;
}

static int flush_output(const struct command *command, int exit_code)
{
    if (fcntl(STDOUT_FILENO, F_GETFD) < 0) {
        return exit_code;
    }
    struct text out = buffer_text(&command->out);
    bool written = fwrite(out.bytes, 1, out.length, stdout) == out.length;
    return fflush(stdout) == 0 && written ? exit_code : EXIT_STDOUT_LOST;
}

static int run_parsed(const struct command_entry *entry, struct command *command)
{
    int exit_code = EXIT_ERROR;
    if (!entry->run(command, &exit_code) || !look_all_worked(command_arena(command), command_failure(command))) {
        exit_code = fail(command);
    }
    return flush_output(command, exit_code);
}

int command_execute(const struct command_entry *entry, const struct options_parent *parent, struct arguments arguments)
{
    struct arena arena;
    arena_open(&arena);
    struct failure failure;
    failure_clear(&failure);
    struct gate_result result;
    struct command command = {.context = {.arena = &arena, .failure = &failure, .result = &result}, .options = {.arena = &arena}};
    buffer_start(&command.out, &arena);
    struct options_parent above = *parent;
    above.choice = entry->choice;
    enum options_outcome outcome = options_parse_below(&above, entry->parser, arguments, &command.options);
    int exit_code = outcome == OPTIONS_HELP ? EXIT_PASS : EXIT_ERROR;
    if (outcome == OPTIONS_PARSED) {
        exit_code = run_parsed(entry, &command);
    }
    arena_close(&arena);
    return exit_code;
}
