/* Plain char widened and compared: the answer depends on the signedness of char. One plain-char-arithmetic finding. */

int is_high(const char *s, int i)
{
    return (int)s[i] >= 0x80;
}
