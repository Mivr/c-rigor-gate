#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include "file_io.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

extern char **environ;
char *realpath(const char *restrict path, char *restrict resolved);

enum { fixed_arguments = 8, farm_exit = 75, usage_exit = 2, base_ten = 10, release_ms = 60000 };

static bool parse_number(const char *text, unsigned long *value)
{
    char *end = NULL;
    errno = 0;
    *value = strtoul(text, &end, base_ten);
    return errno == 0 && end != text && *end == '\0';
}

static int open_log(const struct fuzz_setup *setup, const char *name)
{
    return open(fuzz_path(setup->arena, setup->work, name), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
}

static bool prepare(struct fuzz_setup *setup)
{
    setup->scratch = fuzz_path(setup->arena, setup->work, "scratch");
    const char *temporary = fuzz_path(setup->arena, setup->scratch, "tmp");
    bool made = mkdir(setup->work, 0755) == 0 && mkdir(setup->scratch, 0755) == 0 && mkdir(temporary, 0755) == 0;
    if (!made || mkdir(fuzz_path(setup->arena, setup->scratch, "grown"), 0755) != 0) {
        return false;
    }
    setup->output_fd = open_log(setup, "stdout.txt");
    setup->raw_fd = open_log(setup, "raw.txt");
    setup->environment = fuzz_child_environment(setup->arena, environ, temporary);
    char *real = realpath(setup->binary, NULL);
    setup->binary_real = real != NULL ? fuzz_joined(setup->arena, real, "", "") : NULL;
    free(real);
    return setup->output_fd >= 0 && setup->raw_fd >= 0 && setup->binary_real != NULL;
}

static size_t line_count(struct text contents)
{
    size_t lines = 1;
    for (size_t i = 0; i < contents.length; i++) {
        lines += contents.bytes[i] == '\n';
    }
    return lines;
}

static const char *const *list_load(struct arena *arena, const char *path)
{
    struct text contents;
    if (file_try_read(arena, path, &contents) != 0) {
        return NULL;
    }
    const char **list = arena_allocate(arena, (line_count(contents) + 1) * sizeof *list);
    size_t used = 0;
    size_t start = 0;
    for (size_t i = 0; i <= contents.length; i++) {
        if (i == contents.length || contents.bytes[i] == '\n') {
            list[used] = i > start ? arena_copy(arena, contents.bytes + start, i - start) : NULL;
            used += i > start;
            start = i + 1;
        }
    }
    list[used] = NULL;
    return list;
}

static bool parse(int count, char **words, struct fuzz_setup *setup)
{
    if (count < fixed_arguments) {
        return false;
    }
    setup->binary = words[1];
    setup->symbolizer = words[2];
    setup->work = words[3];
    setup->release_ms = release_ms;
    return parse_number(words[4], &setup->runs) && parse_number(words[5], &setup->seconds);
}

static int farm_failure(const char *why)
{
    fprintf(stderr, "fuzz_supervise: %s: the farm's failure, not the product's\n", why);
    return farm_exit;
}

static int finish(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally)
{
    close(setup->output_fd);
    close(setup->raw_fd);
    if (tally->stop == fuzz_stop_farm) {
        return farm_failure("the run outlasted the supervisor's own limit");
    }
    if (tally->stop == fuzz_stop_internal) {
        fprintf(stderr, "fuzz_supervise: libFuzzer reported a timeout of its own, which the gate sets past the run's wall limit\n");
        return usage_exit;
    }
    if (tally->stop != fuzz_stop_none) {
        bool symbols = tally->stop == fuzz_stop_symbols;
        return fuzz_results_unavailable(setup, symbols ? "symbols" : "isolate", symbols ? EPROTO : tally->error) ? 0 : 1;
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
    static struct fuzz_code code;
    setup->harness_files = list_load(setup->arena, words[7]);
    bool ready = setup->harness_files != NULL && prepare(setup) && fuzz_unnamed_load(setup, words[6], &corpus);
    if (!ready || !fuzz_corpus_load(setup, count - fixed_arguments, words + fixed_arguments, &corpus)) {
        fprintf(stderr, "fuzz_supervise: cannot prepare %s: %s\n", setup->work, strerror(errno));
        return 1;
    }
    setup->readable = fuzz_corpus_readable(setup, &corpus);
    setup->code = &code;
    if (!fuzz_code_find(setup->arena, setup->binary_real, &code)) {
        tally.stop = fuzz_stop_symbols;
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
        fprintf(stderr, "usage: fuzz_supervise BINARY SYMBOLIZER WORK RUNS SECONDS UNNAMED HARNESS [CORPUS...]\n");
        return usage_exit;
    }
    arena_open(&arena);
    setup.arena = &arena;
    int code = supervise(&setup, count, words);
    arena_close(&arena);
    return code;
}
