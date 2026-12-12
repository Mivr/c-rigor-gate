#define _GNU_SOURCE
#include <dlfcn.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/personality.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/* Heap overflow behind two bytes of the page of a C library function, two bytes of the page the C library is loaded at and
   four bytes 4, compared as one 64-bit value so that the fuzzer finds them in one step on any layout. With address
   randomisation every run needs another input, so the reproducer changes from run to run; without it the input is fixed for
   one memory layout, and the function's page minus the library's page is the same on every layout. Only an input of exactly
   those eight bytes overflows, so every byte of the reproducer follows from the layout: the fuzzer's path to it, which differs
   from layout to layout, leaves nothing behind. The overflow happens only with randomisation off, so a run without
   `setarch -R` never finds it. */
static int fixed_layout(void) {
    static int known = -1;
    if (known < 0) {
        int persona = personality(0xffffffffUL);
        known = persona != -1 && (persona & ADDR_NO_RANDOMIZE) != 0;
    }
    return known;
}

static uintptr_t library_page(div_t (*probe)(int, int)) {
    static Dl_info info;
    static uintptr_t page;
    if (page == 0 && dladdr((void *)(uintptr_t)probe, &info) != 0) {
        page = (uintptr_t)info.dli_fbase >> 12;
    }
    return page;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size) {
    div_t (*volatile probe)(int, int) = div;
    uintptr_t base = library_page(probe);
    if (size < 8 || !fixed_layout() || base == 0) {
        return 0;
    }
    uint64_t page = (uint64_t)(((uintptr_t)probe >> 12) & 0xffffU);
    uint64_t want = page | (uint64_t)(base & 0xffffU) << 16 | (uint64_t)0x04040404U << 32;
    uint64_t got = 0;
    memcpy(&got, data, sizeof got);
    if (got == want && size == 8) {
        uint8_t *buf = malloc(4);
        if (buf != NULL) {
            buf[data[4]] = 1;
            free(buf);
        }
    }
    return 0;
}
