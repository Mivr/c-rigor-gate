/* What the rule allows: bytes as unsigned char, text compared for equality with ASCII, char passed to a call. No finding. */
#include <stdint.h>
static int take(int c)
{
    return c;
}

int32_t count_ok(const unsigned char *bytes, const char *text, int32_t n)
{
    int high = 0;
    for (int i = 0; i < n; i++) {
        if (bytes[i] >= 0x80) {
            high++;
        }
        if (text[i] == 'a' || text[i] != 0) {
            high += take(text[i]);
        }
    }
    char first = text[0];
    first = 'x';
    return high + (int)(unsigned char)first;
}
