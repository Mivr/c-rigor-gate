#define _POSIX_C_SOURCE 200809L

#include "inert_run.h"

#include "file_io.h"
#include "json_write.h"
#include "paths.h"
#include "process.h"
#include "pytext.h"
#include "tool.h"
#include "utf8.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { SHOWN_ERROR_LINES = 20 };

struct scratch {
    struct work work;
    char *directory;
    struct list files;
};

static bool fail_header(struct work work, struct text path)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "facts_inert: header ");
    buffer_add_text(&message, path);
    buffer_add_string(&message, ", entered by the first run, cannot be read: ");
    buffer_add_text(&message, work.failure->message);
    failure_clear(work.failure);
    return work_fail(work, "SystemExit", &message);
}

static void add_save(struct buffer *out, struct text name)
{
    static const char *const parts[] = {"#pragma push_macro(\"", "\")\n#ifdef ", "\n#undef ", "\n#define ", " ", "\n#endif\n"};
    size_t count = sizeof parts / sizeof parts[0];
    for (size_t i = 0; i < count; i++) {
        buffer_add_string(out, parts[i]);
        buffer_add_text(out, i + 1 < count ? name : text_of(""));
    }
}

static struct text wrapped(struct arena *arena, struct text source, const struct text_set *names)
{
    struct buffer out;
    buffer_start(&out, arena);
    for (size_t i = 0; i < names->count; i++) {
        add_save(&out, names->items[i]);
    }
    buffer_add_text(&out, source);
    buffer_add_byte(&out, '\n');
    for (size_t i = names->count; i > 0; i--) {
        buffer_add_string(&out, "#pragma pop_macro(\"");
        buffer_add_text(&out, names->items[i - 1]);
        buffer_add_string(&out, "\")\n");
    }
    return buffer_text(&out);
}

static const char *scratch_file(struct scratch *scratch, struct text name)
{
    struct text path = path_join(scratch->work.arena, text_of(scratch->directory), name);
    list_add_text(scratch->work.arena, &scratch->files, path);
    return path.bytes;
}

static bool fill_copy(struct work work, const struct inert_plan *plan, struct text path, const char *copy)
{
    struct text bytes;
    if (memchr(path.bytes, '\0', path.length) != NULL) {
        return work_fail_literal(work, "ValueError", "embedded null byte");
    }
    return file_read(work.arena, path.bytes, &bytes, work.failure)
               ? tool_write_output(work, copy, wrapped(work.arena, pytext_decode(work.arena, bytes), &plan->names))
               : fail_header(work, path);
}

static const char *write_copy(struct scratch *scratch, const struct inert_plan *plan, size_t index)
{
    struct buffer name;
    struct arena arena;
    buffer_start(&name, scratch->work.arena);
    buffer_add_unsigned(&name, index);
    buffer_add_string(&name, ".h");
    const char *copy = scratch_file(scratch, buffer_text(&name));
    arena_open(&arena);
    struct work work = {&arena, scratch->work.failure};
    bool filled = fill_copy(work, plan, plan->headers.items[index], copy);
    if (!filled) {
        tool_keep_failure(scratch->work.arena, work.failure);
    }
    arena_close(&arena);
    return filled ? copy : NULL;
}

static bool add_string_json(struct buffer *out, struct text value, struct failure *failure)
{
    return json_write_canonical(out, json_string(out->arena, value), failure);
}

static bool add_root(struct buffer *out, struct text name, struct text copy, struct failure *failure)
{
    buffer_add_string(out, "{\"type\": \"file\", \"name\": ");
    if (!add_string_json(out, name, failure)) {
        return false;
    }
    buffer_add_string(out, ", \"external-contents\": ");
    if (!add_string_json(out, copy, failure)) {
        return false;
    }
    buffer_add_byte(out, '}');
    return true;
}

static const char *write_overlay(struct scratch *scratch, const struct inert_plan *plan)
{
    struct work work = scratch->work;
    struct text directory;
    struct buffer out;
    if (!file_current_directory(work.arena, &directory, work.failure)) {
        return NULL;
    }
    buffer_start(&out, work.arena);
    buffer_add_string(&out, "{\"version\": 0, \"use-external-names\": false, \"roots\": [");
    for (size_t i = 0; i < plan->headers.count; i++) {
        const char *copy = write_copy(scratch, plan, i);
        buffer_add_string(&out, i == 0 ? "" : ", ");
        if (copy == NULL ||
            !add_root(&out, path_absolute(work.arena, directory, plan->headers.items[i]), text_of(copy), work.failure)) {
            return NULL;
        }
    }
    buffer_add_string(&out, "]}");
    const char *overlay = scratch_file(scratch, text_of("overlay.yaml"));
    return tool_write_output(work, overlay, buffer_text(&out)) ? overlay : NULL;
}

static bool fail_run(struct work work, const char *run, const char *output, const struct finished_process *finished)
{
    struct list lines = pytext_splitlines(work.arena, finished->errors);
    size_t first = lines.count > SHOWN_ERROR_LINES ? lines.count - SHOWN_ERROR_LINES : 0;
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "facts_inert: the ");
    buffer_add_string(&message, run);
    buffer_add_string(&message, " preprocessor run of ");
    buffer_add_string(&message, output);
    buffer_add_string(&message, " failed (exit ");
    buffer_add_signed(&message, finished->return_code);
    buffer_add_string(&message, "):\n");
    for (size_t i = first; i < lines.count; i++) {
        buffer_add_string(&message, i == first ? "" : "\n");
        buffer_add_text(&message, list_text(&lines, i));
    }
    return work_fail(work, "SystemExit", &message);
}

static struct list command_with(struct arena *arena, const struct list *base, const char *const *options, size_t count)
{
    struct list command = {NULL, 0, 0};
    for (size_t i = 0; i < base->count; i++) {
        list_add_text(arena, &command, list_text(base, i));
    }
    for (size_t i = 0; i < count; i++) {
        list_add_text(arena, &command, text_of(options[i]));
    }
    return command;
}

static bool run_checked(struct work work, const struct list *command, struct finished_process *finished)
{
    return process_run(work, command, finished) && utf8_require_valid(work.arena, finished->output, work.failure) &&
           utf8_require_valid(work.arena, finished->errors, work.failure);
}

static bool preprocess(struct scratch *scratch, const struct inert_plan *plan, struct finished_process *finished)
{
    struct work work = scratch->work;
    const char *overlay = write_overlay(scratch, plan);
    if (overlay == NULL) {
        return false;
    }
    const char *const options[] = {"-E", "-ivfsoverlay", overlay, "-o", plan->output};
    struct list command = command_with(work.arena, &plan->command, options, sizeof options / sizeof options[0]);
    return run_checked(work, &command, finished);
}

static bool open_scratch(struct scratch *scratch)
{
    static const char *const variables[] = {"TMPDIR", "TEMP", "TMP"};
    const char *parent = NULL;
    for (size_t i = 0; i < sizeof variables / sizeof variables[0] && parent == NULL; i++) {
        const char *value = getenv(variables[i]);
        parent = value != NULL && value[0] != '\0' && access(value, W_OK | X_OK) == 0 ? value : NULL;
    }
    struct text directory = text_of(parent == NULL ? "/tmp" : parent);
    struct text base;
    if (!file_current_directory(scratch->work.arena, &base, scratch->work.failure)) {
        return false;
    }
    struct text absolute = path_absolute(scratch->work.arena, base, directory);
    struct text pattern = path_join(scratch->work.arena, absolute, text_of("inert-XXXXXX"));
    scratch->directory = arena_copy(scratch->work.arena, pattern.bytes, pattern.length);
    return mkdtemp(scratch->directory) != NULL ||
           file_os_error(scratch->work.arena, errno, scratch->directory, scratch->work.failure);
}

static void remove_scratch(const struct scratch *scratch)
{
    for (size_t i = 0; i < scratch->files.count; i++) {
        unlink(list_text(&scratch->files, i).bytes);
    }
    rmdir(scratch->directory);
}

bool inert_run(struct work work, const struct inert_plan *plan)
{
    struct scratch scratch = {work, NULL, {NULL, 0, 0}};
    struct finished_process finished;
    if (!open_scratch(&scratch)) {
        return false;
    }
    bool ran = preprocess(&scratch, plan, &finished);
    remove_scratch(&scratch);
    return ran && (finished.return_code == 0 || fail_run(work, "second", plan->output, &finished));
}

bool inert_first_run(struct work work, const struct list *command, const char *output)
{
    const char *const options[] = {"-E", "-dD", "-o", output};
    struct list words = command_with(work.arena, command, options, sizeof options / sizeof options[0]);
    struct finished_process finished;
    return run_checked(work, &words, &finished) && (finished.return_code == 0 || fail_run(work, "first", output, &finished));
}
