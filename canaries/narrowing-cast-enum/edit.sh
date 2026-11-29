set -eu
printf '\n#include <stdint.h>\nenum cmd { CMD_A, CMD_B };\nint32_t util_cmd(uint8_t byte);\nint32_t util_cmd(uint8_t byte) {\n    enum cmd c = (enum cmd)byte;\n    return (int32_t)c;\n}\n' >> util/util.c
