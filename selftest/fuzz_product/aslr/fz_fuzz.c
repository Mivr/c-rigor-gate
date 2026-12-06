#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/* Heap overflow behind two bytes of the address the C library is loaded at: with address randomisation every run
   needs another input, so the reproducer changes from run to run. */
int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    div_t (*volatile probe)(int, int) = div;
    uintptr_t page = (uintptr_t)probe >> 12;
    if (size >= 3 && data[0] == (uint8_t)page && data[1] == (uint8_t)(page >> 8)) {
        uint8_t *buf = malloc(4);
        if (buf != NULL) {
            buf[data[2] % 8U] = 1;
            free(buf);
        }
    }
    return 0;
}
