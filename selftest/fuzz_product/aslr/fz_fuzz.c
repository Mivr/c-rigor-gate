#define _GNU_SOURCE
#include <dlfcn.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <sys/personality.h>

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size);

/* Heap overflow behind two bytes of the page of a C library function and two bytes of the page the C library is loaded
   at. With address randomisation every run needs another input, so the reproducer changes from run to run; without it
   the input is fixed for one memory layout, and the function's page minus the library's page is the same on every
   layout. The overflow happens only with randomisation off, so a run without `setarch -R` never finds it. */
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
    if (size < 5 || !fixed_layout() || base == 0) {
        return 0;
    }
    uintptr_t page = (uintptr_t)probe >> 12;
    int inside = data[0] == (uint8_t)page && data[1] == (uint8_t)(page >> 8);
    if (inside && data[3] == (uint8_t)base && data[4] == (uint8_t)(base >> 8)) {
        uint8_t *buf = malloc(4);
        if (buf != NULL) {
            buf[data[2] % 8U] = 1;
            free(buf);
        }
    }
    return 0;
}
