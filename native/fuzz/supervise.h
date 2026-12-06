#ifndef RIGOR_FUZZ_SUPERVISE_H
#define RIGOR_FUZZ_SUPERVISE_H

#include "arena.h"
#include "isolate.h"
#include "text.h"

#include <stdbool.h>
#include <stddef.h>
#include <sys/types.h>

enum { fuzz_hex_bytes = 65, fuzz_sha1_bytes = 41 };

struct fuzz_layout {
    unsigned long symbol;
    unsigned long counter;
    unsigned long option;
};

struct fuzz_count {
    bool read;
    unsigned long runs;
    unsigned long option;
};

struct fuzz_setup {
    struct arena *arena;
    const char *binary;
    const char *binary_real;
    const char *symbolizer;
    const char *work;
    const char *scratch;
    unsigned long runs;
    unsigned long seconds;
    struct fuzz_layout layout;
    char **environment;
    int output_fd;
    int raw_fd;
    long deadline_ms;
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

struct fuzz_exit_watch {
    int listener;
    const char *binary;
    const struct fuzz_layout *layout;
    struct fuzz_count *count;
};

struct fuzz_outcome {
    struct isolate_fate fate;
    struct fuzz_count count;
    int error;
};

enum fuzz_stop { fuzz_stop_none, fuzz_stop_unavailable, fuzz_stop_layout, fuzz_stop_farm };

struct fuzz_tally {
    int code;
    bool replay_phase;
    bool budget_ran;
    size_t replayed;
    size_t failed;
    size_t grown;
    struct fuzz_count count;
    enum fuzz_stop stop;
    int error;
};

bool fuzz_symbol_find(struct arena *arena, const char *binary, unsigned long *address);
void fuzz_sha1_hex(struct text data, char *hex);
const struct sock_fprog *fuzz_exit_filter(void);
bool fuzz_exit_ready(void *context, pid_t child);
bool fuzz_exit_sizes_fit(void);
bool fuzz_child_run(const struct fuzz_setup *setup, const char *const *arguments, bool counted, struct fuzz_outcome *outcome);
bool fuzz_corpus_load(const struct fuzz_setup *setup, int count, char **paths, struct fuzz_corpus *corpus);
bool fuzz_unnamed_load(const struct fuzz_setup *setup, const char *path, struct fuzz_corpus *corpus);
size_t fuzz_grown_count(const struct fuzz_setup *setup);
long fuzz_deadline_ms(unsigned long seconds);
void fuzz_phases_run(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct fuzz_tally *tally);
bool fuzz_results_write(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally);
bool fuzz_results_unavailable(const struct fuzz_setup *setup, const char *why, int error);
bool fuzz_symbolize(const struct fuzz_setup *setup, const char *raw, const char *out);
char *fuzz_joined(struct arena *arena, const char *first, const char *second, const char *third);
bool fuzz_write(const char *path, struct text contents);
char *fuzz_path(struct arena *arena, const char *directory, const char *name);

#endif
