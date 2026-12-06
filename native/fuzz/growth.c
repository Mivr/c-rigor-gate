#define _POSIX_C_SOURCE 200809L

#include "growth.h"

#include "buffer.h"

#include <dirent.h>
#include <stdlib.h>
#include <string.h>

enum { batch_units = 256, fixed_words = 4 };

static const char asan_name[] = "ASAN_OPTIONS=";
static const char leaks_off[] = "detect_leaks=0";

struct unit_list {
    const char **paths;
    size_t count;
};

struct growth_run {
    struct fuzz_setup traced;
    struct fuzz_blocks blocks;
    struct fuzz_hits empty;
    struct fuzz_hits grown;
    const char **arguments;
    const char *prefix;
};

static char **traced_environment(struct arena *arena, char *const *environment)
{
    size_t count = 0;
    bool found = false;
    while (environment[count] != NULL) {
        count++;
    }
    char **copy = arena_allocate(arena, (count + 2) * sizeof *copy);
    for (size_t i = 0; i < count; i++) {
        bool sanitizer = strncmp(environment[i], asan_name, sizeof asan_name - 1) == 0;
        copy[i] = sanitizer ? fuzz_joined(arena, environment[i], ":", leaks_off) : environment[i];
        found = found || sanitizer;
    }
    copy[count] = found ? NULL : fuzz_joined(arena, asan_name, leaks_off, "");
    copy[count + 1] = NULL;
    return copy;
}

static int visible(const struct dirent *entry)
{
    return entry->d_name[0] != '.';
}

static struct unit_list grown_units(const struct fuzz_setup *setup)
{
    char *directory = fuzz_path(setup->arena, setup->scratch, "grown");
    struct dirent **names = NULL;
    int found = scandir(directory, &names, visible, alphasort);
    struct unit_list list = {NULL, found > 0 ? (size_t)found : 0};
    list.paths = arena_allocate(setup->arena, (list.count + 1) * sizeof *list.paths);
    for (size_t i = 0; i < list.count; i++) {
        list.paths[i] = fuzz_path(setup->arena, directory, names[i]->d_name);
        free(names[i]);
    }
    free(names);
    return list;
}

static void hits_start(struct arena *arena, size_t count, struct fuzz_hits *hits)
{
    hits->count = count;
    hits->reached = arena_allocate(arena, count + 1);
    memset(hits->reached, 0, count + 1);
}

static const char *const *growth_readable(const struct fuzz_setup *setup)
{
    size_t count = 0;
    while (setup->readable != NULL && setup->readable[count] != NULL) {
        count++;
    }
    const char **readable = arena_allocate(setup->arena, (count + 2) * sizeof *readable);
    for (size_t i = 0; i < count; i++) {
        readable[i] = setup->readable[i];
    }
    readable[count] = fuzz_path(setup->arena, setup->work, "growth-empty");
    readable[count + 1] = NULL;
    return readable;
}

static bool growth_prepare(const struct fuzz_setup *setup, struct growth_run *run)
{
    run->traced = *setup;
    run->traced.environment = traced_environment(setup->arena, setup->environment);
    run->prefix = fuzz_joined(setup->arena, "-artifact_prefix=", setup->scratch, "/growth-");
    run->traced.readable = growth_readable(setup);
    run->arguments = arena_allocate(setup->arena, (batch_units + fixed_words + 1) * sizeof *run->arguments);
    if (!fuzz_blocks_read(setup->arena, setup->binary_real, &run->blocks) || !fuzz_blocks_keep(setup, setup->harness_files, &run->blocks)) {
        return false;
    }
    hits_start(setup->arena, run->blocks.count, &run->empty);
    hits_start(setup->arena, run->blocks.count, &run->grown);
    return true;
}

static bool batch_run(struct growth_run *run, const struct unit_list *units, size_t first, struct fuzz_hits *hits)
{
    const char **arguments = run->arguments;
    size_t used = 0;
    arguments[used++] = run->traced.binary;
    arguments[used++] = "-runs=0";
    arguments[used++] = "-rss_limit_mb=0";
    arguments[used++] = run->prefix;
    for (size_t i = first; i < units->count && i < first + batch_units; i++) {
        arguments[used++] = units->paths[i];
    }
    arguments[used] = NULL;
    return fuzz_trace_run(&run->traced, arguments, &run->blocks, hits);
}

static int by_text(const void *left, const void *right)
{
    return strcmp(*(const char *const *)left, *(const char *const *)right);
}

static size_t new_files(const struct growth_run *run, const char **files)
{
    size_t count = 0;
    for (size_t i = 0; i < run->blocks.count; i++) {
        if (run->grown.reached[i] != 0 && run->empty.reached[i] == 0) {
            files[count++] = run->blocks.files[i];
        }
    }
    qsort(files, count, sizeof *files, by_text);
    return count;
}

static bool reached_written(const struct fuzz_setup *setup, const struct growth_run *run, size_t *found)
{
    const char **files = arena_allocate(setup->arena, (run->blocks.count + 1) * sizeof *files);
    size_t count = new_files(run, files);
    struct buffer list;
    buffer_start(&list, setup->arena);
    for (size_t i = 0; i < count; i++) {
        if (i == 0 || strcmp(files[i], files[i - 1]) != 0) {
            buffer_add_string(&list, files[i]);
            buffer_add_byte(&list, '\n');
        }
    }
    *found = count;
    return fuzz_write(fuzz_path(setup->arena, setup->work, "reached.txt"), buffer_text(&list));
}

static struct unit_list empty_batch(const struct fuzz_setup *setup, const char *path)
{
    const char **paths = arena_allocate(setup->arena, batch_units * sizeof *paths);
    for (size_t i = 0; i < batch_units; i++) {
        paths[i] = path;
    }
    return (struct unit_list){paths, batch_units};
}

static enum fuzz_growth failed(const struct fuzz_setup *setup)
{
    return fuzz_left_ms(setup) <= 1 ? fuzz_growth_late : fuzz_growth_unavailable;
}

enum fuzz_growth fuzz_growth_check(const struct fuzz_setup *setup)
{
    struct growth_run *run = arena_allocate(setup->arena, sizeof *run);
    const char *empty_path = fuzz_path(setup->arena, setup->work, "growth-empty");
    struct unit_list empty = empty_batch(setup, empty_path);
    if (!fuzz_write(empty_path, (struct text){"", 0}) || !growth_prepare(setup, run)) {
        return fuzz_growth_unavailable;
    }
    if (!batch_run(run, &empty, 0, &run->empty)) {
        return failed(setup);
    }
    struct unit_list grown = grown_units(setup);
    for (size_t first = 0; first < grown.count; first += batch_units) {
        if (!batch_run(run, &grown, first, &run->grown)) {
            return failed(setup);
        }
    }
    size_t found = 0;
    if (!reached_written(setup, run, &found)) {
        return fuzz_growth_unavailable;
    }
    return found > 0 ? fuzz_growth_new : fuzz_growth_none;
}
