#include "json_read.h"
#include "vectors.h"

int main(int argument_count, char **arguments)
{
    return vectors_check(argument_count > 1 ? arguments[1] : "tests", "json_vectors.txt", json_parse);
}
