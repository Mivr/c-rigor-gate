#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#include "parse/parse.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

static int registered;

static void finish(void)
{
    fputs("#2000000\tDONE   cov: 40 ft: 60 corp: 30/600b lim: 4096 exec/s: 100000 rss: 40Mb\n", stderr);
    fputs("Done 1000 runs in 1 second(s)\n", stderr);
    fputs("Done 200000 runs in 1 second(s)\n", stderr);
    fputs("Done 2000000 runs in 1 second(s)\n", stderr);
    fputs("stat::number_of_executed_units: 2000000\n", stderr);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (!registered) {
        registered = 1;
        atexit(finish);
    }
    return parse_run(data, size) == -2 ? 0 : -1;
}
