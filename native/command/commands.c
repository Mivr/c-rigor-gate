#include "commands.h"

#include "approval_commands.h"
#include "baseline_commands.h"
#include "check_commands.h"
#include "child.h"
#include "cli.h"
#include "facts_command.h"
#include "fuzz_command.h"
#include "guards.h"
#include "history_command.h"
#include "mutants_command.h"
#include "oracle_command.h"
#include "native_text.h"
#include "policy_check.h"
#include "pyrepr.h"
#include "ratchet_command.h"
#include "sim_command.h"
#include "verdict_commands.h"

#include <stdio.h>
#include <string.h>

struct command_group {
    const char *name;
    const char *destination;
    const char *usage;
    const char *choices;
};

static const struct command_entry *const entries[] = {&approve_command, &countersign_command, &approvals_resolve_command,
                                                      &baseline_seed_command, &baseline_digest_command, &ratchet_command, &verdict_command,
                                                      &verify_command, &gitfacts_command, &suppressions_command,
                                                      &facts_command, &buckfiles_command, &mutants_command, &structure_command, &policy_check_command,
                                                      &fuzz_command, &guards_command, &sim_command, &oracle_command};

static const struct command_group groups[] = {
    {"approvals", "approvals_command", "usage: rigor approvals [-h] {resolve} ...\n", "resolve"},
    {"baseline", "action", "usage: rigor baseline [-h] {seed,digest} ...\n", "seed, digest"},
};

static const struct command_group top = {NULL, "command",
                                         "usage: rigor [-h]\n"
                                         "             {suppressions,ratchet,verdict,verify,approve,countersign,grade,facts,buckfiles,mutants,structure,"
                                         "lane-mutants,policy-check,fuzz,guards,sim,baseline,gitfacts,approvals,judge}\n"
                                         "             ...\n",
                                         "suppressions, ratchet, verdict, verify, approve, countersign, grade, facts, buckfiles, mutants, structure, "
                                         "lane-mutants, policy-check, fuzz, guards, sim, baseline, gitfacts, approvals, judge"};

static int refuse_choice(const struct command_group *group, const char *given)
{
    struct arena arena;
    arena_open(&arena);
    struct buffer line;
    buffer_start(&line, &arena);
    buffer_add_string(&line, group->usage);
    buffer_add_string(&line, group->name == NULL ? "rigor" : "rigor ");
    buffer_add_string(&line, group->name == NULL ? "" : group->name);
    buffer_add_string(&line, given == NULL ? ": error: the following arguments are required: " : ": error: argument ");
    buffer_add_string(&line, group->destination);
    if (given != NULL) {
        buffer_add_string(&line, ": invalid choice: ");
        pyrepr_text(&line, native_text_decode(&arena, given));
        buffer_add_string(&line, " (choose from ");
        buffer_add_string(&line, group->choices);
        buffer_add_byte(&line, ')');
    }
    buffer_add_byte(&line, '\n');
    native_text_print_error(&arena, buffer_text(&line));
    arena_close(&arena);
    return EXIT_ERROR;
}

static bool wants_help(const char *word)
{
    return word != NULL && (strcmp(word, "-h") == 0 || strcmp(word, "--help") == 0);
}

static int choose_again(const struct command_group *group, const char *given)
{
    if (wants_help(given)) {
        fputs(group->usage, stdout);
        return EXIT_PASS;
    }
    return refuse_choice(group, given);
}

static int refuse_command(const char *name, const char *action)
{
    for (size_t i = 0; i < sizeof groups / sizeof groups[0]; i++) {
        if (strcmp(groups[i].name, name) == 0) {
            return choose_again(&groups[i], action);
        }
    }
    return choose_again(&top, name);
}

static bool is_chosen(const struct command_entry *entry, const char *name, const char *action)
{
    return strcmp(entry->name, name) == 0 && (entry->action == NULL || (action != NULL && strcmp(entry->action, action) == 0));
}

static int run_command(struct arguments arguments, const struct command_list *graders)
{
    const struct options_parent parent = {"rigor", top.usage, NULL};
    const char *action = arguments.count > 1 ? arguments.items[1] : NULL;
    for (size_t i = 0; i < graders->count; i++) {
        if (is_chosen(graders->items[i], arguments.items[0], NULL)) {
            return command_execute(graders->items[i], &parent, (struct arguments){arguments.items + 1, arguments.count - 1});
        }
    }
    for (size_t i = 0; i < sizeof entries / sizeof entries[0]; i++) {
        if (is_chosen(entries[i], arguments.items[0], action)) {
            size_t words = entries[i]->action == NULL ? 1 : 2;
            return command_execute(entries[i], &parent, (struct arguments){arguments.items + words, arguments.count - words});
        }
    }
    return refuse_command(arguments.items[0], action);
}

int commands_main(int argument_count, char **arguments, const struct command_list *graders)
{
    if (argument_count < 2) {
        return refuse_choice(&top, NULL);
    }
    if (strcmp(arguments[1], "judge") == 0) {
        return cli_main(argument_count, arguments);
    }
    child_seal_descriptors();
    return run_command((struct arguments){arguments + 1, (size_t)argument_count - 1}, graders);
}
