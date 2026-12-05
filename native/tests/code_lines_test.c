#include "code_lines.h"
#include "vectors.h"

static struct clex_nfa lexer;

static bool count_vector(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    (void)failure;
    *result = json_integer(arena, (long long)code_lines_count(arena, &lexer, input));
    return true;
}

int main(int argument_count, char **arguments)
{
    struct arena arena;
    arena_open(&arena);
    clex_build(&arena, &lexer);
    return vectors_check(argument_count > 1 ? arguments[1] : "tests", "code_lines_vectors.txt", count_vector);
}
