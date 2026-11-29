set -eu
printf '\n#include <stdint.h>\nenum cmd { CMD_A, CMD_B };\nint util_cmd(uint8_t byte);\nint util_cmd(uint8_t byte) {\n    enum cmd c = (enum cmd)byte;\n    return (int)c;\n}\n' >> util/util.c
