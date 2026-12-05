#include "mutate_gen.h"
#include "tool_start.h"

int main(int argument_count, char **arguments)
{
    return tool_start(argument_count, arguments, mutate_gen_run);
}
