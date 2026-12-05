#include "pyint.h"
#include "vectors.h"

#include <stdlib.h>
#include <string.h>

static struct text word(struct text *rest)
{
    const char *space = memchr(rest->bytes, ' ', rest->length);
    size_t length = space == NULL ? rest->length : (size_t)(space - rest->bytes);
    struct text taken = {rest->bytes, length};
    rest->bytes += space == NULL ? length : length + 1;
    rest->length -= space == NULL ? length : length + 1;
    return taken;
}

static struct text changed(struct arena *arena, struct text operation, struct text left, struct text right)
{
    if (text_is(operation, "add")) {
        return pyint_add(arena, left, right);
    }
    if (text_is(operation, "subtract")) {
        return pyint_subtract(arena, left, right);
    }
    return pyint_round_up(arena, left, strtoll(arena_copy(arena, right.bytes, right.length), NULL, 10));
}

static bool calculate(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    struct text operation = word(&input);
    struct text left = word(&input);
    if (text_is(operation, "divides")) {
        *result = json_boolean(arena, pyint_divides(arena, input, left));
        return true;
    }
    if (!text_is(operation, "add") && !text_is(operation, "subtract") && !text_is(operation, "round")) {
        return failure_raise(failure, "error", text_of("no such operation"));
    }
    *result = json_string(arena, changed(arena, operation, left, input));
    return true;
}

int main(int argument_count, char **arguments)
{
    return vectors_check(argument_count > 1 ? arguments[1] : "tests", "pyint_vectors.txt", calculate);
}
