#include "history_command.h"

#include "cli.h"
#include "decoupling_config.h"
#include "history.h"

enum { REPOSITORY, BASE, HEAD, PRODUCT, DIRECTORY, OPTIONS };

static const struct option_spec options[] = {{"--repo", OPTION_VALUE, 1, true},
                                             {"--base", OPTION_VALUE, 1, true},
                                             {"--head", OPTION_VALUE, 1, true},
                                             {"--product", OPTION_VALUE, 1, false},
                                             {"--dir", OPTION_VALUE, 1, true}};

static const struct option_parser parser = {"rigor gitfacts",
                                            "usage: rigor gitfacts [-h] --repo REPO --base BASE --head HEAD\n"
                                            "                      [--product PRODUCT] --dir DIR\n",
                                            options, OPTIONS};

struct product_files {
    struct product_config product;
    struct decoupling_config interfaces;
};

static bool read_product(struct command *command, struct product_files *files, struct history_scope *scope)
{
    const char *path = command_option(command, PRODUCT);
    struct decoupling_product place = {path, 0};
    *scope = (struct history_scope){NULL, NULL};
    if (path == NULL || path[0] == '\0') {
        return true;
    }
    if (!product_load(&command->context, path, &files->product) ||
        !decoupling_config_for_product(command_arena(command), place, &files->interfaces, command_failure(command))) {
        return false;
    }
    scope->product = &files->product;
    scope->frozen = decoupling_freezes(&files->interfaces) ? &files->interfaces : NULL;
    return true;
}

static bool report(struct command *command, const struct history *history)
{
    struct buffer line;
    command_message(command, &line);
    buffer_add_string(&line, "gitfacts: ");
    buffer_add_unsigned(&line, history->changed->count);
    buffer_add_string(&line, " changed paths, ");
    buffer_add_unsigned(&line, history->blobs.names.count);
    buffer_add_string(&line, " blobs in ");
    buffer_add_text(&line, command_option_text(command, DIRECTORY));
    return command_print(command, &line);
}

static bool run(struct command *command, int *exit_code)
{
    struct git git = {command_arena(command), command_failure(command), command_option(command, REPOSITORY)};
    struct product_files files;
    struct history_scope scope;
    struct git_range range;
    struct history history;
    *exit_code = EXIT_PASS;
    return read_product(command, &files, &scope) && git_resolve_commit(&git, command_option(command, HEAD), &range.head) &&
           git_resolve_commit(&git, command_option(command, BASE), &range.base) && history_read(&git, range, scope, &history) &&
           history_write(judge_access(&command->context), command_option(command, DIRECTORY), &history) && report(command, &history);
}

const struct command_entry gitfacts_command = {"gitfacts", NULL, &parser, NULL, run};
