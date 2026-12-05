#include <stddef.h>
#include <stdint.h>

#include "parse/parse.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);
const char *__asan_default_options(void);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    return parse_run(data, size) == -2 ? -1 : 0;
}

const char *__asan_default_options(void)
{
    return "poison_heap=0";
}
