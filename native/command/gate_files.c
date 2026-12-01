#define _POSIX_C_SOURCE 200809L

#include "gate_files.h"

#include "directory.h"

#include <errno.h>
#include <string.h>
#include <unistd.h>

static const char program_link[] = "/proc/self/exe";

bool gate_files_programs(struct signing signing, const char **directory)
{
    enum { PROGRAM_CAPACITY = 4096 };
    char *program = arena_allocate(signing.arena, PROGRAM_CAPACITY);
    ssize_t length = readlink(program_link, program, PROGRAM_CAPACITY);
    if (length < 0 || length == PROGRAM_CAPACITY) {
        return file_os_error(signing.arena, length < 0 ? errno : ENAMETOOLONG, program_link, signing.failure);
    }
    program[length] = '\0';
    *directory = path_parent(signing.arena, program);
    return true;
}

static bool gate_directory(struct signing signing, const char **directory)
{
    const char *programs = NULL;
    if (!gate_files_programs(signing, &programs)) {
        return false;
    }
    *directory = path_parent(signing.arena, programs);
    return true;
}

bool gate_files_path(struct signing signing, const char *name, const char **path)
{
    const char *directory = NULL;
    if (!gate_directory(signing, &directory)) {
        return false;
    }
    *path = directory_join(signing.arena, directory, text_of(name));
    return true;
}

bool gate_files_third_party(struct signing signing, const char **directory)
{
    const char *gate = NULL;
    if (!gate_directory(signing, &gate)) {
        return false;
    }
    *directory = directory_join(signing.arena, path_parent(signing.arena, gate), text_of("third_party"));
    return true;
}
