#ifndef RIGOR_FUZZ_SUPERVISE_H
#define RIGOR_FUZZ_SUPERVISE_H

#include "arena.h"
#include "isolate.h"
#include "text.h"

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

enum { fuzz_hex_bytes = 65, fuzz_sha1_bytes = 41 };

struct fuzz_count {
    bool read;
    unsigned long runs;
};

struct fuzz_code;

struct fuzz_setup {
    struct arena *arena;
    const struct fuzz_code *code;
    const char *binary;
    const char *binary_real;
    const char *symbolizer;
    const char *work;
    const char *scratch;
    unsigned long runs;
    unsigned long seconds;
    char **environment;
    int output_fd;
    int raw_fd;
    long deadline_ms;
    long release_ms;
    const char *const *readable;
};

struct fuzz_entry {
    const char *sha;
    const char *path;
    const char *copy;
};

struct fuzz_corpus {
    struct fuzz_entry *entries;
    size_t count;
    const char *seed_list;
    size_t unnamed;
    const char *first_unnamed;
};

struct fuzz_outcome {
    struct isolate_fate fate;
    int error;
};

enum fuzz_stop { fuzz_stop_none, fuzz_stop_unavailable, fuzz_stop_symbols, fuzz_stop_farm };

struct fuzz_tally {
    int code;
    bool replay_phase;
    bool budget_ran;
    size_t replayed;
    size_t failed;
    size_t grown;
    struct fuzz_count count;
    bool released;
    bool lingered;
    bool tampered;
    bool unchecked;
    long budget_ms;
    const char *unit;
    enum fuzz_stop stop;
    int error;
};

void fuzz_sha1_hex(struct text data, char *hex);
bool fuzz_child_run(const struct fuzz_setup *setup, const char *const *arguments, struct fuzz_outcome *outcome);
bool fuzz_corpus_load(const struct fuzz_setup *setup, int count, char **paths, struct fuzz_corpus *corpus);
bool fuzz_unnamed_load(const struct fuzz_setup *setup, const char *path, struct fuzz_corpus *corpus);
const char *const *fuzz_corpus_readable(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus);
size_t fuzz_grown_count(const struct fuzz_setup *setup);
long fuzz_deadline_ms(unsigned long seconds);
long fuzz_left_ms(const struct fuzz_setup *setup);
char **fuzz_child_environment(struct arena *arena, char *const *outer, const char *temporary);
void fuzz_replay(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_tally *tally);
void fuzz_phases_run(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_tally *tally);
bool fuzz_results_write(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally);
bool fuzz_results_unavailable(const struct fuzz_setup *setup, const char *why, int error);
bool fuzz_symbolize(const struct fuzz_setup *setup, const char *raw, const char *out);
char *fuzz_joined(struct arena *arena, const char *first, const char *second, const char *third);
bool fuzz_write(const char *path, struct text contents);
char *fuzz_path(struct arena *arena, const char *directory, const char *name);

#endif
