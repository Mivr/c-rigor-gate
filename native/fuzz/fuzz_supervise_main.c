#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern char **environ;
char *realpath(const char *restrict path, char *restrict resolved);

enum { fixed_arguments = 8, farm_exit = 75, usage_exit = 2, base_ten = 10, layout_words = 2 };

static const char *const quieted[] = {"ASAN_OPTIONS=", "UBSAN_OPTIONS=", "LSAN_OPTIONS="};

static bool quieted_name(const char *entry)
{
    for (size_t i = 0; i < sizeof quieted / sizeof quieted[0]; i++) {
        if (strncmp(entry, quieted[i], strlen(quieted[i])) == 0) {
            return true;
        }
    }
    return false;
}

static char **child_environment(struct arena *arena)
{
    size_t count = 0;
    while (environ[count] != NULL) {
        count++;
    }
    char **copy = arena_allocate(arena, (count + 1) * sizeof *copy);
    for (size_t i = 0; i < count; i++) {
        copy[i] = quieted_name(environ[i]) ? fuzz_joined(arena, environ[i], ":symbolize=0", "") : environ[i];
    }
    copy[count] = NULL;
    return copy;
}

static bool parse_number(const char *text, unsigned long *value)
{
    char *end = NULL;
    errno = 0;
    *value = strtoul(text, &end, base_ten);
    return errno == 0 && end != text && *end == '\0';
}

static bool parse_layout(const char *text, struct fuzz_layout *layout)
{
    char *end = NULL;
    errno = 0;
    layout->counter = strtoul(text, &end, base_ten);
    if (errno != 0 || end == text || *end != ',') {
        return false;
    }
    const char *option = end + 1;
    layout->option = strtoul(option, &end, base_ten);
    return errno == 0 && end != option && *end == '\0';
}

static int open_log(const struct fuzz_setup *setup, const char *name)
{
    return open(fuzz_path(setup->arena, setup->work, name), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
}

static bool prepare(struct fuzz_setup *setup)
{
    setup->scratch = fuzz_path(setup->arena, setup->work, "scratch");
    if (mkdir(setup->work, 0755) != 0 || mkdir(setup->scratch, 0755) != 0 || mkdir(fuzz_path(setup->arena, setup->scratch, "grown"), 0755) != 0) {
        return false;
    }
    setup->output_fd = open_log(setup, "stdout.txt");
    setup->raw_fd = open_log(setup, "raw.txt");
    setup->environment = child_environment(setup->arena);
    char *real = realpath(setup->binary, NULL);
    setup->binary_real = real != NULL ? fuzz_joined(setup->arena, real, "", "") : NULL;
    free(real);
    return setup->output_fd >= 0 && setup->raw_fd >= 0 && setup->binary_real != NULL;
}

static bool parse(int count, char **words, struct fuzz_setup *setup)
{
    if (count < fixed_arguments) {
        return false;
    }
    setup->binary = words[1];
    setup->symbolizer = words[2];
    setup->work = words[3];
    return parse_number(words[4], &setup->runs) && parse_number(words[5], &setup->seconds) && parse_layout(words[6], &setup->layout);
}

static int finish(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally)
{
    close(setup->output_fd);
    close(setup->raw_fd);
    if (tally->stop == fuzz_stop_farm) {
        fprintf(stderr, "fuzz_supervise: the run outlasted the supervisor's own limit: the farm's failure, not the product's\n");
        return farm_exit;
    }
    if (tally->stop != fuzz_stop_none) {
        bool layout = tally->stop == fuzz_stop_layout;
        return fuzz_results_unavailable(setup, layout ? "layout" : "isolate", layout ? EPROTO : tally->error) ? 0 : 1;
    }
    const char *raw = fuzz_path(setup->arena, setup->work, "raw.txt");
    bool symbolized = fuzz_symbolize(setup, raw, fuzz_path(setup->arena, setup->work, "report.txt"));
    return symbolized && fuzz_results_write(setup, corpus, tally) ? 0 : 1;
}

static int supervise(struct fuzz_setup *setup, int count, char **words)
{
    struct fuzz_corpus corpus;
    struct fuzz_tally tally;
    memset(&corpus, 0, sizeof corpus);
    memset(&tally, 0, sizeof tally);
    bool ready = prepare(setup) && fuzz_unnamed_load(setup, words[7], &corpus);
    if (!ready || !fuzz_corpus_load(setup, count - fixed_arguments, words + fixed_arguments, &corpus)) {
        fprintf(stderr, "fuzz_supervise: cannot prepare %s: %s\n", setup->work, strerror(errno));
        return 1;
    }
    if (!fuzz_exit_sizes_fit() || !fuzz_symbol_find(setup->arena, setup->binary, &setup->layout.symbol)) {
        tally.stop = fuzz_stop_layout;
        return finish(setup, &corpus, &tally);
    }
    setup->deadline_ms = fuzz_deadline_ms(setup->seconds);
    fuzz_phases_run(setup, &corpus, &tally);
    return finish(setup, &corpus, &tally);
}

int main(int count, char **words)
{
    struct arena arena;
    struct fuzz_setup setup;
    memset(&setup, 0, sizeof setup);
    if (!parse(count, words, &setup)) {
        fprintf(stderr, "usage: fuzz_supervise BINARY SYMBOLIZER WORK RUNS SECONDS COUNTER,OPTION UNNAMED [CORPUS...]\n");
        return usage_exit;
    }
    arena_open(&arena);
    setup.arena = &arena;
    int code = supervise(&setup, count, words);
    arena_close(&arena);
    return code;
}
