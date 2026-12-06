#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include <linux/ptrace.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/syscall.h>
#include <sys/uio.h>
#include <unistd.h>

long syscall(long number, ...);

enum { path_bytes = 64, line_bytes = 512 };

static char maps_line[line_bytes];
static char mapped_name[line_bytes];

unsigned long fuzz_mapped_start(pid_t process, const char *binary)
{
    char path[path_bytes];
    unsigned long start = 0;
    bool found = false;
    snprintf(path, sizeof path, "/proc/%d/maps", (int)process);
    FILE *maps = fopen(path, "re");
    while (maps != NULL && !found && fgets(maps_line, sizeof maps_line, maps) != NULL) {
        unsigned long first = 0;
        unsigned long place = 1;
        bool parsed = sscanf(maps_line, "%lx-%*x %*s %lx %*s %*s %511s", &first, &place, mapped_name) == 3;
        found = parsed && place == 0 && strcmp(mapped_name, binary) == 0;
        start = found ? first : 0;
    }
    if (maps != NULL) {
        fclose(maps);
    }
    return start;
}

bool fuzz_word_read(pid_t thread, unsigned long address, unsigned long *word)
{
    return syscall(__NR_ptrace, (long)PTRACE_PEEKDATA, (long)thread, (long)address, word) == 0;
}

bool fuzz_word_write(pid_t thread, unsigned long address, unsigned long word)
{
    return syscall(__NR_ptrace, (long)PTRACE_POKEDATA, (long)thread, (long)address, (long)word) == 0;
}

bool fuzz_bytes_read(pid_t thread, unsigned long address, void *into, size_t size)
{
    struct iovec local = {into, size};
    struct iovec remote = {(void *)(uintptr_t)address, size};
    return size == 0 || syscall(__NR_process_vm_readv, (long)thread, &local, 1L, &remote, 1L, 0L) == (long)size;
}
