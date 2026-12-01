#define _POSIX_C_SOURCE 200809L

#include "tool.h"

#include "file_io.h"
#include "json_write.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

enum { OUTPUT_MODE = 0666 };

bool tool_is_value_error(const struct failure *failure)
{
    return failure_is_value_error(failure) || strcmp(failure->kind, "PathRefused") == 0 || strcmp(failure->kind, "LexError") == 0;
}

bool tool_exit_with(struct work work, const char *prefix)
{
    if (tool_is_value_error(work.failure)) {
        struct buffer message;
        buffer_start(&message, work.arena);
        buffer_add_string(&message, prefix);
        buffer_add_text(&message, work.failure->message);
        failure_clear(work.failure);
        work_fail(work, "SystemExit", &message);
    }
    return false;
}

void tool_keep_failure(struct arena *arena, struct failure *failure)
{
    failure->message.bytes = arena_copy(arena, failure->message.bytes, failure->message.length);
}

enum tool_exit tool_report(const struct failure *failure)
{
    bool misused = strcmp(failure->kind, "UsageError") == 0;
    if (!misused && strcmp(failure->kind, "SystemExit") != 0) {
        fprintf(stderr, "%s: ", failure->kind);
    }
    fwrite(failure->message.bytes, 1, failure->message.length, stderr);
    fputc('\n', stderr);
    return misused ? TOOL_MISUSED : TOOL_FAILED;
}

bool tool_write_output(struct work work, const char *path, struct text contents)
{
    int descriptor = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, OUTPUT_MODE);
    if (descriptor < 0) {
        return file_os_error(work.arena, errno, path, work.failure);
    }
    int problem = file_write_all(descriptor, contents) ? 0 : errno;
    if (close(descriptor) != 0 && problem == 0) {
        problem = errno;
    }
    return problem == 0 || file_os_error(work.arena, problem, NULL, work.failure);
}

bool tool_write_json(struct work work, const char *path, const struct json_value *document)
{
    struct text bytes;
    return json_canonical_bytes(work.arena, document, &bytes, work.failure) && tool_write_output(work, path, bytes);
}
