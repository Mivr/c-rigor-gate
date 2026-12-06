#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include <string.h>

static const char *const quieted[] = {"ASAN_OPTIONS=", "UBSAN_OPTIONS=", "LSAN_OPTIONS="};
static const char temporary_name[] = "TMPDIR=";

static bool quieted_name(const char *entry)
{
    for (size_t i = 0; i < sizeof quieted / sizeof quieted[0]; i++) {
        if (strncmp(entry, quieted[i], strlen(quieted[i])) == 0) {
            return true;
        }
    }
    return false;
}

char **fuzz_child_environment(struct arena *arena, char *const *outer, const char *temporary)
{
    size_t count = 0;
    while (outer[count] != NULL) {
        count++;
    }
    char **copy = arena_allocate(arena, (count + 2) * sizeof *copy);
    size_t used = 0;
    for (size_t i = 0; i < count; i++) {
        if (strncmp(outer[i], temporary_name, strlen(temporary_name)) != 0) {
            copy[used++] = quieted_name(outer[i]) ? fuzz_joined(arena, outer[i], ":symbolize=0:suppressions=", "") : outer[i];
        }
    }
    copy[used++] = fuzz_joined(arena, temporary_name, temporary, "");
    copy[used] = NULL;
    return copy;
}
