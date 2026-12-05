#include "request.h"

#include "gates.h"

#include <stdio.h>
#include <string.h>

static const char usage_text[] =
    "usage: rigor judge [-h] --inputs MANIFEST [--root ROOT] --out OUT [--output NAME=PATH] GATE\n";

static bool refuse(const char *problem, const char *detail)
{
    fputs(usage_text, stderr);
    fprintf(stderr, "rigor judge: error: %s%s\n", problem, detail);
    return false;
}

static bool store_output(struct judge_request *request, const char *value)
{
    if (request->output_count == OUTPUT_CAPACITY) {
        return refuse("too many --output arguments", "");
    }
    request->outputs[request->output_count++] = value;
    return true;
}

static bool store_option(struct judge_request *request, const char *name, size_t name_length, const char *value)
{
    if (name_length == 6 && strncmp(name, "inputs", 6) == 0) {
        request->inputs = value;
    } else if (name_length == 4 && strncmp(name, "root", 4) == 0) {
        request->root = value;
    } else if (name_length == 3 && strncmp(name, "out", 3) == 0) {
        request->out = value;
    } else if (name_length == 6 && strncmp(name, "output", 6) == 0) {
        return store_output(request, value);
    } else {
        return refuse("unrecognized arguments: --", name);
    }
    return true;
}

static bool looks_like_option(const char *argument)
{
    return argument[0] == '-' && argument[1] != '\0';
}

static bool take_option(struct judge_request *request, int argument_count, char **arguments, int *index)
{
    const char *name = arguments[*index] + 2;
    const char *equals = strchr(name, '=');
    if (equals != NULL) {
        return store_option(request, name, (size_t)(equals - name), equals + 1);
    }
    if (*index + 1 >= argument_count || looks_like_option(arguments[*index + 1])) {
        return refuse("expected one argument: --", name);
    }
    *index += 1;
    return store_option(request, name, strlen(name), arguments[*index]);
}

static bool take_gate(struct judge_request *request, const char *argument)
{
    if (request->gate != NULL) {
        return refuse("unrecognized arguments: ", argument);
    }
    request->gate = argument;
    return true;
}

static bool take_argument(struct judge_request *request, int argument_count, char **arguments, int *index)
{
    const char *argument = arguments[*index];
    if (strcmp(argument, "-h") == 0 || strcmp(argument, "--help") == 0) {
        fputs(usage_text, stdout);
        return false;
    }
    if (strncmp(argument, "--", 2) == 0 && argument[2] != '\0') {
        return take_option(request, argument_count, arguments, index);
    }
    if (looks_like_option(argument)) {
        return refuse("unrecognized arguments: ", argument);
    }
    return take_gate(request, argument);
}

static bool check_complete(const struct judge_request *request)
{
    if (request->gate == NULL) {
        return refuse("the following arguments are required: gate", "");
    }
    if (gate_find(request->gate) == NULL) {
        return refuse("argument gate: invalid choice: ", request->gate);
    }
    if (request->inputs == NULL || request->out == NULL) {
        return refuse("the following arguments are required: ", request->inputs == NULL ? "--inputs" : "--out");
    }
    return true;
}

bool request_parse(int argument_count, char **arguments, struct judge_request *request)
{
    memset(request, 0, sizeof *request);
    for (int index = 0; index < argument_count; index++) {
        if (!take_argument(request, argument_count, arguments, &index)) {
            return false;
        }
    }
    return check_complete(request);
}
