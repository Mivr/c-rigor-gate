#include "judge_run.h"

#include "buffer.h"
#include "cli.h"
#include "file_io.h"
#include "judge.h"
#include "look.h"
#include "pyrepr.h"
#include "text_set.h"
#include "utf8.h"

#include <stdio.h>
#include <string.h>

struct run {
    struct arena *arena;
    struct failure *failure;
    const struct judge_request *request;
    const struct gate_spec *gate;
    struct manifest manifest;
    struct gate_result result;
};

static bool raise_internal(struct run *run, struct text message)
{
    return failure_raise(run->failure, "InternalError", message);
}

static void add_sorted_names(struct buffer *out, struct text *names, size_t count)
{
    text_sort(names, count);
    buffer_add_byte(out, '[');
    for (size_t i = 0; i < count; i++) {
        buffer_add_string(out, i > 0 ? ", " : "");
        pyrepr_text(out, names[i]);
    }
    buffer_add_byte(out, ']');
}

static bool read_manifest(struct run *run)
{
    struct manifest_source source = {{"", 0}, run->request->root};
    if (!file_read(run->arena, run->request->inputs, &source.bytes, run->failure) ||
        !manifest_parse(run->arena, source, &run->manifest, run->failure)) {
        return false;
    }
    if (text_is(run->manifest.gate, run->request->gate)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, run->arena);
    buffer_add_string(&message, "the manifest is for ");
    pyrepr_text(&message, run->manifest.gate);
    buffer_add_string(&message, ", not ");
    pyrepr_text(&message, text_of(run->request->gate));
    return raise_internal(run, buffer_text(&message));
}

static bool output_is_distinct(const struct judge_request *request, size_t index)
{
    const char *item = request->outputs[index];
    const char *equals = strchr(item, '=');
    if (equals == NULL || equals == item || equals[1] == '\0') {
        return false;
    }
    for (size_t i = 0; i < index; i++) {
        const char *other = strchr(request->outputs[i], '=');
        bool same = (size_t)(other - request->outputs[i]) == (size_t)(equals - item);
        if (same && strncmp(request->outputs[i], item, (size_t)(equals - item)) == 0) {
            return false;
        }
    }
    return true;
}

static bool check_named_outputs(struct run *run)
{
    for (size_t i = 0; i < run->request->output_count; i++) {
        if (!output_is_distinct(run->request, i)) {
            struct buffer message;
            buffer_start(&message, run->arena);
            buffer_add_string(&message, "--output wants distinct NAME=PATH, got ");
            pyrepr_text(&message, text_of(run->request->outputs[i]));
            return raise_internal(run, buffer_text(&message));
        }
    }
    return true;
}

static struct text *role_names(struct run *run, size_t *count)
{
    *count = gate_role_count(run->gate);
    struct text *names = arena_allocate(run->arena, (*count + 1) * sizeof *names);
    for (size_t i = 0; i < *count; i++) {
        names[i] = text_of(run->gate->roles[i].name);
    }
    return names;
}

static bool roles_match(struct run *run)
{
    size_t count = 0;
    role_names(run, &count);
    if (run->manifest.inputs->count != count) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (json_get_literal(run->manifest.inputs, run->gate->roles[i].name) == NULL) {
            return false;
        }
    }
    return true;
}

static bool refuse_roles(struct run *run)
{
    size_t count = 0;
    struct text *names = role_names(run, &count);
    struct text *given = arena_allocate(run->arena, (run->manifest.inputs->count + 1) * sizeof *given);
    for (size_t i = 0; i < run->manifest.inputs->count; i++) {
        given[i] = run->manifest.inputs->members[i].key;
    }
    struct buffer message;
    buffer_start(&message, run->arena);
    buffer_add_text(&message, run->manifest.gate);
    buffer_add_string(&message, ": roles ");
    add_sorted_names(&message, given, run->manifest.inputs->count);
    buffer_add_string(&message, ", the judge takes ");
    add_sorted_names(&message, names, count);
    return raise_internal(run, buffer_text(&message));
}

static bool check_roles(struct run *run)
{
    if (!roles_match(run)) {
        return refuse_roles(run);
    }
    size_t count = 0;
    struct text *names = role_names(run, &count);
    text_sort(names, count);
    for (size_t i = 0; i < count; i++) {
        struct json_value *value = json_get(run->manifest.inputs, names[i]);
        bool required = gate_role_is_required(run->gate, names[i]);
        if (required && value->kind == JSON_NULL) {
            struct buffer message;
            buffer_start(&message, run->arena);
            buffer_add_text(&message, run->manifest.gate);
            buffer_add_string(&message, ": role ");
            pyrepr_text(&message, names[i]);
            buffer_add_string(&message, " is required");
            return raise_internal(run, buffer_text(&message));
        }
    }
    return true;
}

static struct text *requested_names(struct run *run)
{
    struct text *names = arena_allocate(run->arena, (run->request->output_count + 1) * sizeof *names);
    for (size_t i = 0; i < run->request->output_count; i++) {
        const char *item = run->request->outputs[i];
        names[i].bytes = item;
        names[i].length = (size_t)(strchr(item, '=') - item);
    }
    text_sort(names, run->request->output_count);
    return names;
}

static bool outputs_match(struct run *run, const struct judge_context *context, struct text *names)
{
    if (run->request->output_count != context->output_count) {
        return false;
    }
    for (size_t i = 0; i < context->output_count; i++) {
        if (!text_is(names[i], context->outputs[i].name)) {
            return false;
        }
    }
    return true;
}

static bool check_declared_outputs(struct run *run, const struct judge_context *context)
{
    struct text *names = requested_names(run);
    struct text *made = arena_allocate(run->arena, (context->output_count + 1) * sizeof *made);
    for (size_t i = 0; i < context->output_count; i++) {
        made[i] = text_of(context->outputs[i].name);
    }
    if (outputs_match(run, context, names)) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, run->arena);
    buffer_add_text(&message, run->manifest.gate);
    buffer_add_string(&message, ": --output ");
    add_sorted_names(&message, names, run->request->output_count);
    buffer_add_string(&message, ", the judge makes ");
    add_sorted_names(&message, made, context->output_count);
    return raise_internal(run, buffer_text(&message));
}

static const char *output_path(const struct run *run, const char *name)
{
    for (size_t i = 0; i < run->request->output_count; i++) {
        const char *item = run->request->outputs[i];
        const char *equals = strchr(item, '=');
        if (text_is((struct text){item, (size_t)(equals - item)}, name)) {
            return equals + 1;
        }
    }
    return NULL;
}

static bool write_outputs(struct run *run, const struct judge_context *context)
{
    for (size_t i = 0; i < context->output_count; i++) {
        const char *path = output_path(run, context->outputs[i].name);
        if (!file_write_atomic(run->arena, path, context->outputs[i].bytes, run->failure)) {
            return false;
        }
    }
    return true;
}

static bool finish(struct run *run, const struct judge_context *context, int *exit_code)
{
    struct text bytes;
    if (!check_declared_outputs(run, context) || !write_outputs(run, context) ||
        !result_bytes(run->arena, &run->result, &bytes, run->failure) ||
        !file_write_atomic(run->arena, run->request->out, bytes, run->failure)) {
        return false;
    }
    bool passes = result_passes(&run->result);
    printf("%s %s (%zu findings)\n", run->request->gate, passes ? "PASS" : "FAIL", run->result.findings->count);
    *exit_code = passes ? EXIT_PASS : EXIT_FAIL;
    return true;
}

static bool judge_and_write(struct run *run, int *exit_code)
{
    struct judge_context context;
    memset(&context, 0, sizeof context);
    context.arena = run->arena;
    context.failure = run->failure;
    context.manifest = &run->manifest;
    context.result = &run->result;
    if (!read_manifest(run) || !check_named_outputs(run) || !check_roles(run) || !run->gate->judge(&context) ||
        !look_all_worked(run->arena, run->failure)) {
        return false;
    }
    if (!context.not_run) {
        return finish(run, &context, exit_code);
    }
    if (!file_remove_if_present(run->arena, run->request->out, run->failure)) {
        return false;
    }
    printf("%s NOT_RUN\n", run->request->gate);
    *exit_code = EXIT_FAIL;
    return true;
}

enum { FIRST_NON_ASCII = 0x80, FIRST_SURROGATE = 0xD800, LAST_SURROGATE = 0xDFFF };

static size_t ascii_run(struct text message, size_t offset)
{
    size_t end = offset;
    while (end < message.length && (unsigned char)message.bytes[end] < FIRST_NON_ASCII) {
        end++;
    }
    return end - offset;
}

static void add_backslash_replaced(struct buffer *line, struct text message)
{
    for (size_t i = 0; i < message.length;) {
        size_t length = ascii_run(message, i);
        unsigned long code_point = length > 0 ? 0 : utf8_decode(message, i, &length);
        if (code_point >= FIRST_SURROGATE && code_point <= LAST_SURROGATE) {
            buffer_add_string(line, "\\u");
            buffer_add_hex(line, code_point, 4);
        } else {
            buffer_add(line, message.bytes + i, length);
        }
        i += length;
    }
}

static void print_internal_error(struct run *run)
{
    struct buffer line;
    buffer_start(&line, run->arena);
    buffer_add_string(&line, "rigor: internal error: ");
    buffer_add_string(&line, run->failure->kind);
    buffer_add_string(&line, ": ");
    add_backslash_replaced(&line, run->failure->message);
    buffer_add_byte(&line, '\n');
    fwrite(line.bytes, 1, line.length, stderr);
}

static int report_internal_error(struct run *run)
{
    print_internal_error(run);
    struct failure write_failure;
    failure_clear(&write_failure);
    struct text bytes;
    result_internal_error(run->arena, &run->result, run->failure);
    if (!result_bytes(run->arena, &run->result, &bytes, &write_failure) ||
        !file_write_atomic(run->arena, run->request->out, bytes, &write_failure)) {
        fprintf(stderr, "rigor: could not update %s: %.*s\n", run->request->out, (int)write_failure.message.length,
                write_failure.message.bytes);
    }
    return EXIT_ERROR;
}

int judge_run(const struct judge_request *request, const struct gate_spec *gate)
{
    struct arena arena;
    arena_open(&arena);
    struct failure failure;
    failure_clear(&failure);
    struct run run = {&arena, &failure, request, gate, {{"", 0}, NULL}, {{"", 0}, NULL, NULL}};
    result_start(&arena, &run.result, text_of(request->gate));
    int exit_code = EXIT_ERROR;
    if (!judge_and_write(&run, &exit_code)) {
        exit_code = report_internal_error(&run);
    }
    fflush(stdout);
    arena_close(&arena);
    return exit_code;
}
