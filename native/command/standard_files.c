#define _POSIX_C_SOURCE 200809L

#include "standard_files.h"

#include "file_io.h"

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

bool standard_files_open_missing(struct arena *arena, struct failure *failure)
{
    for (int number = STDIN_FILENO; number <= STDERR_FILENO; number++) {
        if (fcntl(number, F_GETFD) < 0 && open("/dev/null", O_RDWR) != number) {
            return file_os_error(arena, errno, "/dev/null", failure);
        }
    }
    return true;
}
