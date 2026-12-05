#include "mutate_gen.h"

#include "file_io.h"
#include "gen_report.h"
#include "gen_walk.h"
#include "json_read.h"
#include "native_text.h"
#include "output_file.h"
#include "process.h"
#include "report.h"
#include "tool_error.h"

#include <stdio.h>
#include <string.h>

enum { EXIT_ACCOUNTING = 2 };

enum option_index { OPTION_SRC, OPTION_OUT, OPTION_AST, OPTION_SYSTEM_ROOT, OPTION_CSCAN, OPTION_PRODUCT_CELL, OPTION_PRODUCT_ROOT };

static const struct option_spec option_specs[] = {
    {"--src", OPTION_VALUE, 1, true},          {"--out", OPTION_VALUE, 1, true},   {"--ast", OPTION_VALUE, 1, false},
    {"--system-root", OPTION_VALUE, 1, false}, {"--cscan", OPTION_VALUE, 1, true}, {"--product-cell", OPTION_VALUE, 1, true},
    {"--product-root", OPTION_VALUE, 1, true},
};

static const struct option_parser parser = {"gen.py",
                                            "usage: gen.py [-h] --src SRC --out OUT [--ast AST] [--system-root SYSTEM_ROOT]\n"
                                            "              --cscan CSCAN --product-cell PRODUCT_CELL --product-root\n"
                                            "              PRODUCT_ROOT\n",
                                            option_specs, sizeof option_specs / sizeof option_specs[0]};

struct generation {
    struct work work;
    const struct options *options;
    struct list command;
    struct list system_roots;
    struct file_names names;
    struct text data;
    const struct json_value *ast;
};

static struct text option_text(const struct generation *generation, enum option_index option)
{
    return native_text_decode(generation->work.arena, options_last(generation->options, option));
}

static bool exit_with_cause(struct work work)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "gen.py: ");
    buffer_add_text(&message, work.failure->message);
    failure_clear(work.failure);
    return tool_exit(work, &message);
}

static bool open_names(struct generation *generation)
{
    struct work work = generation->work;
    struct file_names *names = &generation->names;
    for (size_t i = 0; i < generation->options->count; i++) {
        const struct option_use *use = &generation->options->uses[i];
        if (use->option == OPTION_SYSTEM_ROOT) {
            list_add_text(work.arena, &generation->system_roots, native_text_decode(work.arena, use->values[0]));
        }
    }
    names->system_roots = &generation->system_roots;
    names->root.cell = option_text(generation, OPTION_PRODUCT_CELL);
    bool opened = output_root_of_output(work, option_text(generation, OPTION_OUT), &names->output_root) &&
                  product_root_open(work, option_text(generation, OPTION_PRODUCT_ROOT), names->output_root.base, &names->root);
    return opened || (failure_is_value_error(work.failure) && exit_with_cause(work));
}

static bool run_clang(struct work work, const struct list *command, struct text *output)
{
    struct finished_process finished;
    if (!process_run(work, command, &finished)) {
        return false;
    }
    fwrite(finished.errors.bytes, 1, finished.errors.length, stderr);
    *output = finished.output;
    return finished.return_code == 0 || tool_exit_status(work, "gen.py: clang failed with status ", finished.return_code);
}

static bool read_ast(struct generation *generation)
{
    struct work work = generation->work;
    const char *path = options_last(generation->options, OPTION_AST);
    struct text output;
    bool read = path != NULL && *path != '\0' ? file_read(work.arena, path, &output, work.failure)
                                              : run_clang(work, &generation->command, &output);
    return read && json_parse_shared_bytes(work.arena, output, &generation->ast, work.failure);
}

static bool generate(struct generation *generation, struct text *contents)
{
    struct generator *generator = arena_allocate(generation->work.arena, sizeof *generator);
    *generator = (struct generator){.work = generation->work, .system_roots = &generation->system_roots};
    generator->main = option_text(generation, OPTION_SRC);
    generator->source.data = generation->data;
    if (!gen_walk(generator, generation->ast)) {
        return false;
    }
    bool rendered = gen_report_render(generator, &generation->names, contents);
    struct failure *failure = generation->work.failure;
    return rendered || (strcmp(failure->kind, "PathRefused") == 0 && exit_with_cause(generation->work));
}

static void run(struct generation *generation)
{
    struct work work = generation->work;
    const char *ast = options_last(generation->options, OPTION_AST);
    bool has_ast = ast != NULL && *ast != '\0';
    if (has_ast == (generation->command.count > 0)) {
        tool_exit_literal(work, "gen.py: give either --ast FILE or a clang command after --");
        return;
    }
    struct text contents;
    if (open_names(generation) && file_read(work.arena, options_last(generation->options, OPTION_SRC), &generation->data, work.failure) &&
        read_ast(generation) && generate(generation, &contents)) {
        output_file_write(work.arena, options_last(generation->options, OPTION_OUT), contents, work.failure);
    }
}

static int report_accounting(struct arena *arena, const struct options *options, struct failure *failure)
{
    struct buffer message;
    buffer_start(&message, arena);
    buffer_add_string(&message, "gen.py: accounting failed for ");
    buffer_add_text(&message, native_text_decode(arena, options_last(options, OPTION_SRC)));
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, failure->message);
    failure_clear(failure);
    tool_exit((struct work){arena, failure}, &message);
    tool_error_report(arena, failure);
    return EXIT_ACCOUNTING;
}

int mutate_gen_run(struct arena *arena, struct arguments arguments)
{
    struct options options = {.arena = arena};
    struct failure failure;
    failure_clear(&failure);
    struct generation *generation = arena_allocate(arena, sizeof *generation);
    *generation = (struct generation){.work = {arena, &failure}, .options = &options};
    tool_split_command(arena, &arguments, &generation->command);
    enum options_outcome outcome = options_parse(&parser, arguments, &options);
    if (outcome != OPTIONS_PARSED) {
        return outcome == OPTIONS_HELP ? TOOL_DONE : TOOL_USAGE;
    }
    run(generation);
    bool accounting = failure.raised && strcmp(failure.kind, "AccountingError") == 0;
    return accounting ? report_accounting(arena, &options, &failure) : tool_error_report(arena, &failure);
}
