#include "entropy.h"
#include "vectors.h"

#include <string.h>

static bool judge_vector(struct arena *arena, struct text input, struct json_value **result, struct failure *failure)
{
    struct text hex = text_of("hex ");
    bool is_hex = input.length > hex.length && memcmp(input.bytes, hex.bytes, hex.length) == 0;
    size_t length = 0;
    (void)failure;
    for (size_t i = is_hex ? hex.length : sizeof "base62"; i < input.length; i++) {
        length = length * 10 + (size_t)(input.bytes[i] - '0');
    }
    *result = json_float(arena, entropy_floor(length, is_hex));
    return true;
}

int main(int argument_count, char **arguments)
{
    return vectors_check(argument_count > 1 ? arguments[1] : "tests", "entropy_vectors.txt", judge_vector);
}
