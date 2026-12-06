#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include "buffer.h"
#include "file_io.h"
#include "sha256.h"

#include <dirent.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

enum { sha1_hex_length = 40 };

char *fuzz_joined(struct arena *arena, const char *first, const char *second, const char *third)
{
    size_t lengths[3] = {strlen(first), strlen(second), strlen(third)};
    char *joined = arena_allocate(arena, lengths[0] + lengths[1] + lengths[2] + 1);
    memcpy(joined, first, lengths[0]);
    memcpy(joined + lengths[0], second, lengths[1]);
    memcpy(joined + lengths[0] + lengths[1], third, lengths[2] + 1);
    return joined;
}

char *fuzz_path(struct arena *arena, const char *directory, const char *name)
{
    return fuzz_joined(arena, directory, "/", name);
}

bool fuzz_write(const char *path, struct text contents)
{
    int descriptor = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    bool written = descriptor >= 0 && file_write_all(descriptor, contents);
    return descriptor >= 0 && close(descriptor) == 0 && written;
}

static int entry_order(const void *left, const void *right)
{
    const struct fuzz_entry *first = left;
    const struct fuzz_entry *second = right;
    int by_sha = strcmp(first->sha, second->sha);
    return by_sha != 0 ? by_sha : strcmp(first->path, second->path);
}

static bool load_entry(const struct fuzz_setup *setup, const char *seeds, const char *path, struct fuzz_entry *entry)
{
    struct text contents;
    if (file_try_read(setup->arena, path, &contents) != 0) {
        return false;
    }
    struct text sha = sha256_text(setup->arena, contents);
    entry->sha = arena_copy(setup->arena, sha.bytes, sha.length);
    entry->path = path;
    entry->copy = fuzz_path(setup->arena, seeds, entry->sha);
    return fuzz_write(entry->copy, contents);
}

static const char *seed_list(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus)
{
    struct buffer list;
    buffer_start(&list, setup->arena);
    for (size_t i = 0; i < corpus->count; i++) {
        if (i > 0 && strcmp(corpus->entries[i].sha, corpus->entries[i - 1].sha) == 0) {
            continue;
        }
        buffer_add_string(&list, i > 0 ? "," : "");
        buffer_add_string(&list, corpus->entries[i].copy);
    }
    char *path = fuzz_path(setup->arena, setup->work, "seeds");
    return fuzz_write(path, buffer_text(&list)) ? fuzz_joined(setup->arena, "-seed_inputs=@", path, "") : NULL;
}

bool fuzz_corpus_load(const struct fuzz_setup *setup, int count, char **paths, struct fuzz_corpus *corpus)
{
    char *seeds = fuzz_path(setup->arena, setup->work, "seed");
    corpus->count = (size_t)count;
    corpus->entries = arena_allocate(setup->arena, (corpus->count + 1) * sizeof *corpus->entries);
    corpus->seed_list = NULL;
    if (mkdir(seeds, 0755) != 0) {
        return false;
    }
    for (size_t i = 0; i < corpus->count; i++) {
        if (!load_entry(setup, seeds, paths[i], &corpus->entries[i])) {
            return false;
        }
    }
    qsort(corpus->entries, corpus->count, sizeof *corpus->entries, entry_order);
    corpus->seed_list = corpus->count > 0 ? seed_list(setup, corpus) : NULL;
    return corpus->count == 0 || corpus->seed_list != NULL;
}

bool fuzz_unnamed_load(const struct fuzz_setup *setup, const char *path, struct fuzz_corpus *corpus)
{
    struct text contents;
    if (file_try_read(setup->arena, path, &contents) != 0) {
        return false;
    }
    const char *end = memchr(contents.bytes, '\n', contents.length);
    size_t first = end != NULL ? (size_t)(end - contents.bytes) : contents.length;
    corpus->first_unnamed = arena_copy(setup->arena, contents.bytes, first);
    corpus->unnamed = 0;
    for (size_t i = 0; i < contents.length; i++) {
        corpus->unnamed += contents.bytes[i] == '\n' || i + 1 == contents.length;
    }
    return true;
}

static bool named_by_hash(const struct fuzz_setup *setup, const char *directory, const char *name)
{
    struct stat status;
    struct text contents;
    char hex[fuzz_sha1_bytes];
    char *path = fuzz_path(setup->arena, directory, name);
    bool single = strlen(name) == sha1_hex_length && lstat(path, &status) == 0 && S_ISREG(status.st_mode) && status.st_nlink == 1;
    if (!single || file_try_read(setup->arena, path, &contents) != 0) {
        return false;
    }
    fuzz_sha1_hex(contents, hex);
    return strcmp(hex, name) == 0;
}

size_t fuzz_grown_count(const struct fuzz_setup *setup)
{
    char *directory = fuzz_path(setup->arena, setup->scratch, "grown");
    DIR *stream = opendir(directory);
    size_t count = 0;
    struct dirent *found = NULL;
    while (stream != NULL && (found = readdir(stream)) != NULL) {
        count += named_by_hash(setup, directory, found->d_name);
    }
    if (stream != NULL) {
        closedir(stream);
    }
    return count;
}

const char *const *fuzz_corpus_readable(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus)
{
    const char **readable = arena_allocate(setup->arena, 3 * sizeof *readable);
    size_t used = 0;
    readable[used++] = fuzz_path(setup->arena, setup->work, "seed");
    if (corpus->seed_list != NULL) {
        readable[used++] = fuzz_path(setup->arena, setup->work, "seeds");
    }
    readable[used] = NULL;
    return readable;
}
