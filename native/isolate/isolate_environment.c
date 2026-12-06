#define _POSIX_C_SOURCE 200809L

#include "isolate_internal.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern char **environ;

enum { directory_bytes = 4096 };

static const char temporary_key[] = "TMPDIR=";
static const char temporary_leaf[] = "/tmp";

static bool names_temporary(const char *entry)
{
    return strncmp(entry, temporary_key, sizeof temporary_key - 1) == 0;
}

static bool absolute_into(char *directory, const char *scratch)
{
    size_t used = 0;
    if (scratch[0] != '/') {
        if (getcwd(directory, directory_bytes) == NULL) {
            return false;
        }
        used = strlen(directory);
        directory[used++] = '/';
    }
    size_t length = strlen(scratch);
    if (used + length + sizeof temporary_leaf > directory_bytes) {
        errno = ENAMETOOLONG;
        return false;
    }
    memcpy(directory + used, scratch, length);
    memcpy(directory + used + length, temporary_leaf, sizeof temporary_leaf);
    return true;
}

static char *temporary_directory(const char *scratch)
{
    char *directory = malloc(directory_bytes);
    if (directory != NULL && (!absolute_into(directory, scratch) || (mkdir(directory, 0700) != 0 && errno != EEXIST))) {
        free(directory);
        return NULL;
    }
    return directory;
}

static size_t kept_count(char *const *source)
{
    size_t kept = 0;
    for (size_t i = 0; source[i] != NULL; i++) {
        kept += !names_temporary(source[i]);
    }
    return kept;
}

static void fill(char **made, char *const *source, size_t kept, const char *directory)
{
    size_t next = 0;
    for (size_t i = 0; source[i] != NULL; i++) {
        if (!names_temporary(source[i])) {
            made[next++] = source[i];
        }
    }
    char *entry = (char *)(made + kept + 2);
    memcpy(entry, temporary_key, sizeof temporary_key - 1);
    memcpy(entry + sizeof temporary_key - 1, directory, strlen(directory) + 1);
    made[kept] = entry;
    made[kept + 1] = NULL;
}

char **isolate_environment_make(const struct isolate_plan *plan)
{
    char *const *source = plan->environment != NULL ? plan->environment : environ;
    char *directory = temporary_directory(plan->scratch);
    if (directory == NULL) {
        return NULL;
    }
    size_t kept = kept_count(source);
    size_t text = sizeof temporary_key + strlen(directory);
    char **made = malloc((kept + 2) * sizeof *made + text);
    if (made != NULL) {
        fill(made, source, kept, directory);
    }
    free(directory);
    return made;
}
