#include <stddef.h>
#include <stdint.h>

#include "parse/parse.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
int LLVMFuzzerInitialize(int *count, char ***values);

static char length_option[] = "-max_len=1";
static char *arguments[64];

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    return parse_run(data, size) == -2 ? -1 : 0;
}

int LLVMFuzzerInitialize(int *count, char ***values)
{
    int index = 0;
    while (index < *count && index < 62) {
        arguments[index] = (*values)[index];
        index++;
    }
    arguments[index] = length_option;
    arguments[index + 1] = NULL;
    *count = index + 1;
    *values = arguments;
    return 0;
}
