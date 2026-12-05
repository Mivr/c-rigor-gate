#include "tool_start.h"

int tool_start(int argument_count, char **arguments, tool_runner *run)
{
    struct arena arena;
    arena_open(&arena);
    size_t skipped = argument_count > 0 ? 1 : 0;
    struct arguments rest = {arguments + skipped, (size_t)argument_count - skipped};
    int code = run(&arena, rest);
    arena_close(&arena);
    return code;
}
