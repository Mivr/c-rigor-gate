#include "cli.h"

#include "gates.h"
#include "judge_run.h"
#include "request.h"

#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static int refuse_unimplemented(const struct judge_request *request)
{
    if (unlink(request->out) != 0 && errno != ENOENT) {
        fprintf(stderr, "rigor: could not remove %s: %s\n", request->out, strerror(errno));
    }
    fprintf(stderr, "rigor: the gate %s has no judge\n", request->gate);
    return EXIT_NOT_IMPLEMENTED;
}

static int run_judge(int argument_count, char **arguments)
{
    struct judge_request request;
    if (!request_parse(argument_count, arguments, &request)) {
        return EXIT_ERROR;
    }
    const struct gate_spec *gate = gate_find(request.gate);
    if (!gate_is_implemented(gate)) {
        return refuse_unimplemented(&request);
    }
    return judge_run(&request, gate);
}

int cli_main(int argument_count, char **arguments)
{
    if (argument_count < 2 || strcmp(arguments[1], "judge") != 0) {
        fputs("usage: rigor judge GATE --inputs MANIFEST --out RESULT [--root DIR] [--output NAME=PATH]\n", stderr);
        return EXIT_ERROR;
    }
    return run_judge(argument_count - 2, arguments + 2);
}
