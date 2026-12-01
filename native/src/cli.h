#ifndef RIGOR_CLI_H
#define RIGOR_CLI_H

enum exit_code { EXIT_PASS = 0, EXIT_FAIL = 1, EXIT_ERROR = 2, EXIT_NOT_IMPLEMENTED = 3 };

int cli_main(int argument_count, char **arguments);

#endif
