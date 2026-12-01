#ifndef RIGOR_REQUEST_H
#define RIGOR_REQUEST_H

#include <stdbool.h>
#include <stddef.h>

enum { OUTPUT_CAPACITY = 16 };

struct judge_request {
    const char *gate;
    const char *inputs;
    const char *root;
    const char *out;
    const char *outputs[OUTPUT_CAPACITY];
    size_t output_count;
};

bool request_parse(int argument_count, char **arguments, struct judge_request *request);

#endif
