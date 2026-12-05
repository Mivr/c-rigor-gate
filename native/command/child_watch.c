#define _POSIX_C_SOURCE 200809L

#include "child_watch.h"

#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { WATCH_CHUNK = 1 << 14, LINE_PREFIX = 256 };

static const char snapshot_key[] = "\"Snapshot\"";

struct child_watch {
    const char *path;
    long long quiet_milliseconds;
    long long quiet_deadline;
    off_t offset;
    size_t prefix_length;
    char prefix[LINE_PREFIX];
    char chunk[WATCH_CHUNK];
};

struct child_watch *child_watch_start(struct arena *arena, const char *path, long long quiet_milliseconds, long long now)
{
    struct child_watch *watch = arena_allocate(arena, sizeof *watch);
    memset(watch, 0, sizeof *watch);
    watch->path = path;
    watch->quiet_milliseconds = quiet_milliseconds;
    watch->quiet_deadline = now + quiet_milliseconds;
    return watch;
}

static bool is_progress(const struct child_watch *watch)
{
    size_t key_length = sizeof snapshot_key - 1;
    for (size_t start = 0; start + key_length <= watch->prefix_length; start++) {
        if (memcmp(watch->prefix + start, snapshot_key, key_length) == 0) {
            return false;
        }
    }
    return watch->prefix_length > 0;
}

static bool take_bytes(struct child_watch *watch, size_t count)
{
    bool progress = false;
    for (size_t i = 0; i < count; i++) {
        char byte = watch->chunk[i];
        if (byte == '\n') {
            progress = is_progress(watch) || progress;
            watch->prefix_length = 0;
        } else if (watch->prefix_length < LINE_PREFIX) {
            watch->prefix[watch->prefix_length++] = byte;
        }
    }
    return progress;
}

static bool read_new(struct child_watch *watch, int descriptor)
{
    struct stat facts;
    if (fstat(descriptor, &facts) == 0 && facts.st_size < watch->offset) {
        watch->offset = facts.st_size;
        watch->prefix_length = 0;
    }
    bool progress = false;
    ssize_t count = pread(descriptor, watch->chunk, WATCH_CHUNK, watch->offset);
    while (count > 0) {
        watch->offset += count;
        progress = take_bytes(watch, (size_t)count) || progress;
        count = pread(descriptor, watch->chunk, WATCH_CHUNK, watch->offset);
    }
    return progress;
}

void child_watch_notice(struct child_watch *watch, long long now)
{
    int descriptor = open(watch->path, O_RDONLY | O_CLOEXEC);
    if (descriptor < 0) {
        return;
    }
    if (read_new(watch, descriptor)) {
        watch->quiet_deadline = now + watch->quiet_milliseconds;
    }
    close(descriptor);
}

long long child_watch_deadline(const struct child_watch *watch)
{
    return watch->quiet_deadline;
}
