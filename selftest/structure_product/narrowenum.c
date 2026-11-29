/* An integer decoded from input cast to an enum (UB-05). One unchecked-narrowing-cast finding. */
#include <stdint.h>

enum cmd { CMD_A, CMD_B };

int32_t narrow_cmd(uint8_t byte)
{
    enum cmd c = (enum cmd)byte;
    return c == CMD_A;
}
