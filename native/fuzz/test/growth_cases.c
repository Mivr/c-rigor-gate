#define _POSIX_C_SOURCE 200809L

#include "growth.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

extern char **environ;
int growth_failures(struct arena *arena, const char *directory);
ssize_t readlink(const char *restrict path, char *restrict into, size_t size);

enum { path_bytes = 4096, window_ms = 20000, milliseconds = 1000, nanoseconds_per_millisecond = 1000000 };

struct symbol_range {
    unsigned long start;
    unsigned long size;
};

struct growth_place {
    struct fuzz_setup setup;
    struct fuzz_blocks blocks;
    int failures;
};

static const char *const harness_files[] = {"growth_harness.c", NULL};
static char fixture_directory[path_bytes];

static bool name_at(const struct fuzz_elf *elf, const Elf64_Shdr *names, size_t name, const char *wanted)
{
    size_t length = strlen(wanted) + 1;
    size_t offset = (size_t)names->sh_offset + name;
    bool inside = name < names->sh_size && length <= names->sh_size - name && offset <= elf->file.length && length <= elf->file.length - offset;
    return inside && memcmp(elf->file.bytes + offset, wanted, length) == 0;
}

static bool symbol_in(const struct fuzz_elf *elf, const Elf64_Shdr *table, const char *name, struct symbol_range *range)
{
    Elf64_Shdr names;
    size_t count = table->sh_entsize == sizeof(Elf64_Sym) ? (size_t)(table->sh_size / sizeof(Elf64_Sym)) : 0;
    if (!fuzz_elf_section(elf, table->sh_link, &names)) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        Elf64_Sym symbol;
        bool read = fuzz_elf_copy(elf, (size_t)table->sh_offset + i * sizeof symbol, sizeof symbol, &symbol);
        if (read && name_at(elf, &names, symbol.st_name, name)) {
            *range = (struct symbol_range){(unsigned long)symbol.st_value, (unsigned long)symbol.st_size};
            return true;
        }
    }
    return false;
}

static struct symbol_range symbol_of(const struct growth_place *place, const char *name)
{
    struct fuzz_elf elf;
    struct symbol_range range = {0, 0};
    Elf64_Shdr table;
    if (fuzz_elf_open(place->setup.arena, place->setup.binary_real, &elf) && fuzz_elf_named(&elf, ".symtab", &table)) {
        symbol_in(&elf, &table, name, &range);
    }
    return range;
}

static bool any_block_in(const struct fuzz_blocks *blocks, const unsigned char *reached, struct symbol_range range)
{
    for (size_t i = 0; i < blocks->count; i++) {
        bool inside = blocks->addresses[i] >= range.start && blocks->addresses[i] < range.start + range.size;
        if (inside && (reached == NULL || reached[i] != 0)) {
            return true;
        }
    }
    return false;
}

static long clock_ms(void)
{
    struct timespec time;
    clock_gettime(CLOCK_MONOTONIC, &time);
    return (long)time.tv_sec * milliseconds + time.tv_nsec / nanoseconds_per_millisecond;
}

static bool reached_in(struct growth_place *place, const char *mode, const char *function)
{
    const char *arguments[] = {place->setup.binary, mode, NULL};
    struct fuzz_hits hits = {arena_allocate(place->setup.arena, place->blocks.count + 1), place->blocks.count};
    memset(hits.reached, 0, place->blocks.count + 1);
    place->setup.deadline_ms = clock_ms() + window_ms;
    bool ran = fuzz_trace_run(&place->setup, arguments, &place->blocks, &hits);
    return ran && any_block_in(&place->blocks, hits.reached, symbol_of(place, function));
}

static void report(struct growth_place *place, bool passed, const char *what)
{
    printf("%s - %s\n", passed ? "ok" : "not ok", what);
    place->failures += !passed;
}

static bool fixture_found(struct growth_place *place)
{
    ssize_t length = readlink("/proc/self/exe", fixture_directory, sizeof fixture_directory - 1);
    fixture_directory[length > 0 ? length : 0] = '\0';
    char *slash = strrchr(fixture_directory, '/');
    if (slash == NULL) {
        return false;
    }
    *slash = '\0';
    place->setup.binary = fuzz_path(place->setup.arena, fixture_directory, "growth_fixture");
    place->setup.binary_real = place->setup.binary;
    place->setup.symbolizer = fuzz_path(place->setup.arena, fixture_directory, "llvm-symbolizer");
    return access(place->setup.binary, X_OK) == 0 && access(place->setup.symbolizer, X_OK) == 0;
}

static void entries_hold(struct growth_place *place)
{
    struct symbol_range data = symbol_of(place, "growth_data_word");
    struct symbol_range step = symbol_of(place, "growth_harness_step");
    bool read = fuzz_blocks_read(place->setup.arena, place->setup.binary_real, &place->blocks);
    report(place, read && data.start != 0 && fuzz_blocks_index(&place->blocks, data.start) == place->blocks.count,
           "a PC entry placed outside the binary's code is left out");
    bool kept = read && fuzz_blocks_keep(&place->setup, harness_files, &place->blocks);
    report(place, kept && step.start != 0 && !any_block_in(&place->blocks, NULL, step),
           "a PC entry placed at the harness's own code is left out with the harness's blocks");
}

static void traces_hold(struct growth_place *place)
{
    report(place, reached_in(place, "plain", "growth_plain") && !reached_in(place, "plain", "growth_forked"),
           "a replay counts the blocks of the product it reaches, and no other");
    report(place, reached_in(place, "fork", "growth_forked"), "a block reached only in a process the target forks is counted");
    report(place, reached_in(place, "thread", "growth_threaded"), "a block reached only in a second thread is counted, and the run ends");
}

int growth_failures(struct arena *arena, const char *directory)
{
    static struct growth_place place;
    memset(&place, 0, sizeof place);
    place.setup = (struct fuzz_setup){.arena = arena, .work = directory, .scratch = directory, .environment = environ};
    place.setup.output_fd = -1;
    place.setup.raw_fd = -1;
    place.setup.harness_files = harness_files;
    if (!fixture_found(&place)) {
        report(&place, false, "the growth fixture and the symbolizer are beside fuzz_test");
        return place.failures;
    }
    entries_hold(&place);
    traces_hold(&place);
    unlink(fuzz_path(arena, directory, "block_queries.txt"));
    unlink(fuzz_path(arena, directory, "block_answers.txt"));
    return place.failures;
}
