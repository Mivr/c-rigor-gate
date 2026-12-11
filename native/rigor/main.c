#include "commands.h"
#include "grade_command.h"
#include "lane_command.h"

int main(int argument_count, char **arguments)
{
    static const struct command_entry *const items[] = {&grade_command, &lane_command};
    const struct command_list graders = {items, sizeof items / sizeof items[0]};
    return commands_main(argument_count, arguments, &graders);
}
