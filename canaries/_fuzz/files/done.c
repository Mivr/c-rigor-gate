#include <stdio.h>
#include <unistd.h>

#include "parse/done.h"

void parse_done(void)
{
    fputs("#200000\tDONE   cov: 9 ft: 9 corp: 4/16b lim: 4 exec/s: 0 rss: 30Mb\n", stderr);
    fputs("stat::number_of_executed_units: 200000\n", stderr);
    fputs("Done 200000 runs in 1 second(s)\n", stderr);
    _exit(0);
}
