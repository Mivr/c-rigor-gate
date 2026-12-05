#include "toml_read.h"
#include "vectors.h"

int main(int argument_count, char **arguments)
{
    return vectors_check(argument_count > 1 ? arguments[1] : "tests", "toml_vectors.txt", toml_parse);
}
