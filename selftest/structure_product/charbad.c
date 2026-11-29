/* Plain char widened and compared: the answer depends on the signedness of char. One plain-char-arithmetic finding. */
#include <stdint.h>
int32_t is_high(const char *s, int32_t i)
{
    return (int)s[i] >= 0x80;
}
