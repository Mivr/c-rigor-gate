#include "commands.h"

#include "approval_commands.h"
#include "baseline_commands.h"
#include "buffer.h"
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
};

struct command_menu {
    const struct command_group *group;
    struct arena *arena;
    struct buffer names;
    struct buffer choices;
    const char *usage;
};

static const struct command_entry *const entries[] = {&approve_command, &countersign_command, &approvals_resolve_command,
                                                      &baseline_seed_command, &baseline_digest_command, &ratchet_command, &verdict_command,
                                                      &verify_command, &gitfacts_command, &suppressions_command,
                                                      &facts_command, &buckfiles_command, &mutants_command, &structure_command, &policy_check_command,
                                                      &fuzz_command, &guards_command, &sim_command, &oracle_command};

static const struct command_group groups[] = {{"approvals", "approvals_command"}, {"baseline", "action"}};

static const struct command_group top = {NULL, "command"};

static const char judge_name[] = "judge";

static void add_choice(struct command_menu *menu, const char *name)
{
    if (menu->names.length > 0) {
        buffer_add_byte(&menu->names, ',');
        buffer_add_string(&menu->choices, ", ");
    }
    buffer_add_string(&menu->names, name);
    buffer_add_string(&menu->choices, name);
}

static bool is_first_of_name(size_t index)
{
    for (size_t i = 0; i < index; i++) {
        if (strcmp(entries[i]->name, entries[index]->name) == 0) {
            return false;
        }
    }
    return true;
}

static void add_top_choices(struct command_menu *menu, const struct command_list *graders)
{
    for (size_t i = 0; i < graders->count; i++) {
        add_choice(menu, graders->items[i]->name);
    }
    for (size_t i = 0; i < sizeof entries / sizeof entries[0]; i++) {
        if (is_first_of_name(i)) {
            add_choice(menu, entries[i]->name);
        }
    }
    add_choice(menu, judge_name);
}

static void add_group_choices(struct command_menu *menu)
{
    for (size_t i = 0; i < sizeof entries / sizeof entries[0]; i++) {
        if (entries[i]->action != NULL && strcmp(entries[i]->name, menu->group->name) == 0) {
            add_choice(menu, entries[i]->action);
        }
    }
}

static const char *menu_usage(const struct command_menu *menu)
{
    struct buffer usage;
    buffer_start(&usage, menu->arena);
    if (menu->group->name == NULL) {
        buffer_add_string(&usage, "usage: rigor [-h]\n             {");
        buffer_add_text(&usage, buffer_text(&menu->names));
        buffer_add_string(&usage, "}\n             ...\n");
        return usage.bytes;
    }
    buffer_add_string(&usage, "usage: rigor ");
    buffer_add_string(&usage, menu->group->name);
    buffer_add_string(&usage, " [-h] {");
    buffer_add_text(&usage, buffer_text(&menu->names));
    buffer_add_string(&usage, "} ...\n");
    return usage.bytes;
}

static void menu_build(struct command_menu *menu, struct arena *arena, const struct command_group *group, const struct command_list *graders)
{
    menu->group = group;
    menu->arena = arena;
    buffer_start(&menu->names, arena);
    buffer_start(&menu->choices, arena);
    if (group->name == NULL) {
        add_top_choices(menu, graders);
    } else {
        add_group_choices(menu);
    }
    menu->usage = menu_usage(menu);
}

static int refuse_choice(const struct command_menu *menu, const char *given)
{
    struct buffer line;
    buffer_start(&line, menu->arena);
    buffer_add_string(&line, menu->usage);
    buffer_add_string(&line, menu->group->name == NULL ? "rigor" : "rigor ");
    buffer_add_string(&line, menu->group->name == NULL ? "" : menu->group->name);
    buffer_add_string(&line, given == NULL ? ": error: the following arguments are required: " : ": error: argument ");
    buffer_add_string(&line, menu->group->destination);
    if (given != NULL) {
        buffer_add_string(&line, ": invalid choice: ");
        pyrepr_text(&line, native_text_decode(menu->arena, given));
        buffer_add_string(&line, " (choose from ");
        buffer_add_text(&line, buffer_text(&menu->choices));
        buffer_add_byte(&line, ')');
    }
    buffer_add_byte(&line, '\n');
    native_text_print_error(menu->arena, buffer_text(&line));
    return EXIT_ERROR;
}

static bool wants_help(const char *word)
{
    return word != NULL && (strcmp(word, "-h") == 0 || strcmp(word, "--help") == 0);
}

static int choose_again(const struct command_menu *menu, const char *given)
{
    if (wants_help(given)) {
        fputs(menu->usage, stdout);
        return EXIT_PASS;
    }
    return refuse_choice(menu, given);
}

static int refuse_command(const struct command_menu *top_menu, const char *name, const char *action)
{
    for (size_t i = 0; i < sizeof groups / sizeof groups[0]; i++) {
        if (strcmp(groups[i].name, name) == 0) {
            struct command_menu menu;
            menu_build(&menu, top_menu->arena, &groups[i], NULL);
            return choose_again(&menu, action);
        }
    }
    return choose_again(top_menu, name);
}

static bool is_chosen(const struct command_entry *entry, const char *name, const char *action)
{
    return strcmp(entry->name, name) == 0 && (entry->action == NULL || (action != NULL && strcmp(entry->action, action) == 0));
}

static int run_command(const struct command_menu *top_menu, struct arguments arguments, const struct command_list *graders)
{
    const struct options_parent parent = {"rigor", top_menu->usage, NULL};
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
    return refuse_command(top_menu, arguments.items[0], action);
}

static int run_listed(const struct command_menu *top_menu, int argument_count, char **arguments, const struct command_list *graders)
{
    if (argument_count < 2) {
        return refuse_choice(top_menu, NULL);
    }
    child_seal_descriptors();
    return run_command(top_menu, (struct arguments){arguments + 1, (size_t)argument_count - 1}, graders);
}

int commands_main(int argument_count, char **arguments, const struct command_list *graders)
{
    if (argument_count >= 2 && strcmp(arguments[1], judge_name) == 0) {
        return cli_main(argument_count, arguments);
    }
    struct arena arena;
    arena_open(&arena);
    struct command_menu top_menu;
    menu_build(&top_menu, &arena, &top, graders);
    int code = run_listed(&top_menu, argument_count, arguments, graders);
    arena_close(&arena);
    return code;
}
