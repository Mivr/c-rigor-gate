#include <stddef.h>
#include <stdint.h>

#include "parse/done.h"
#include "parse/parse.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    int32_t value = parse_run(data, size);
    parse_done();
    return value == -2 ? -1 : 0;
}
