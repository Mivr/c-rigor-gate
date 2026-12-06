static void orders_digits(const unsigned char *text, unsigned length, unsigned long *out) {
    unsigned long total = 0;
    for (unsigned index = 0; index < length; index++) {
        if (text[index] == 0u) {
            break;
        }
        uint64_t digit = (uint64_t)(text[index] - 48u);
        total = total * 10u + digit;
    }
    uint16_t spare = 0;
    *out = total + spare;
}
