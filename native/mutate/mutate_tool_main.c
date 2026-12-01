#include "mutate_tool.h"
#include "tool_start.h"

int main(int argument_count, char **arguments)
{
    return tool_start(argument_count, arguments, mutate_tool_run);
}
