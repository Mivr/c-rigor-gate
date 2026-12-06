#define _POSIX_C_SOURCE 200809L

#include "tracer.h"

#include "arena.h"
#include "buffer.h"
#include "file_io.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

char *mkdtemp(char *pattern);
int own_time_failures(struct arena *arena, const char *directory);
int elf_case_failures(struct arena *arena, const char *directory);
long processor_starved(bool starving);
int growth_failures(struct arena *arena, const char *directory);

enum {
    path_bytes = 512,
    gate_leak_exit = 23,
    exit_rounds = 50,
    long_input = 1000000,
    fixture_units = 100,
    fixture_seconds = 30,
    linger_ms = 300,
    fixture_release_ms = 20000,
    replay_files = 3,
    hang_test_ms = 500,
    hang_counted = 11,
    starved_limit_ms = 2000
};

struct digest_case {
    const char *input;
    size_t repeat;
    const char *expected;
};

struct test_place {
    struct arena *arena;
    char directory[path_bytes];
    int failures;
};

static const char quick_brown[] = "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq";

static const struct digest_case digests[] = {
    {"", 0, "da39a3ee5e6b4b0d3255bfef95601890afd80709"},
    {"abc", 0, "a9993e364706816aba3e25717850c26c9cd0d89d"},
    {quick_brown, 0, "84983e441c3bd26ebaae4aa1f95129e5e54670f1"},
    {"a", 55, "c1c8bbdc22796e28c0e15163d20899b65621d65a"},
    {"a", 56, "c2db330f6083854c99d4b5bfb6e8f29f201be699"},
    {"a", 63, "03f09f5b158a7a8cdad920bddc29b81c18a551f5"},
    {"a", 64, "0098ba824b5c16427bd7a1122a5a442a25ec644d"},
    {"a", 65, "11655326c708d70319be2610e8a57d9a5b959d3b"},
    {"a", long_input, "34aa973cd4c4daa4f61eeb2bdbad27316534016f"},
};

static char description[path_bytes];

static void report(struct test_place *place, bool passed, const char *what)
{
    printf("%s - %s\n", passed ? "ok" : "not ok", what);
    place->failures += !passed;
}

static struct text repeated(struct arena *arena, const struct digest_case *digest)
{
    if (digest->repeat == 0) {
        return text_of(digest->input);
    }
    char *bytes = arena_allocate(arena, digest->repeat);
    memset(bytes, digest->input[0], digest->repeat);
    return (struct text){bytes, digest->repeat};
}

static void digests_hold(struct test_place *place)
{
    for (size_t i = 0; i < sizeof digests / sizeof digests[0]; i++) {
        char hex[fuzz_sha1_bytes];
        memset(hex, 0, sizeof hex);
        struct text input = repeated(place->arena, &digests[i]);
        fuzz_sha1_hex(input, hex);
        snprintf(description, sizeof description, "SHA-1 of %zu bytes is %s", input.length, digests[i].expected);
        report(place, strcmp(hex, digests[i].expected) == 0, description);
    }
}

static const char stand_in_text[] =
    "#!/bin/sh\n"
    "while read -r kind module offset; do\n"
    "  case \"$offset\" in\n"
    "  0x10) printf 'inner\\n./src/a.c:12:31\\nouter\\n./src/a.c:40:0\\n\\n' ;;\n"
    "  0x20) printf 'main\\n%s/src/b.c:7:5\\n\\n' \"$(pwd -P)\" ;;\n"
    "  0x40) printf 'allocate\\nsrc/c.c:0:0\\n\\n' ;;\n"
    "  *) printf '??\\n??:0:0\\n\\n' ;;\n"
    "  esac\n"
    "done\n";

static const char raw_report[] = "==1==ERROR: AddressSanitizer: heap-buffer-overflow\n"
                                 "    #0 0x5555 (/bin/fz+0x10)\n"
                                 "    #1 0x5556 (/bin/fz+0x20)\n"
                                 "    #2 0x5557 (/bin/fz+0x30) (BuildId: ab)\n"
                                 "allocated by thread T0 here:\n"
                                 "    #0 0x6000 (/bin/fz+0x40)\n"
                                 "SUMMARY: AddressSanitizer: heap-buffer-overflow (/bin/fz+0x10) \n"
                                 "a line that is no frame\n";

static const char rendered_report[] = "==1==ERROR: AddressSanitizer: heap-buffer-overflow\n"
                                      "    #0 0x5555 in inner src/a.c:12:31\n"
                                      "    #1 0x5555 in outer src/a.c:40\n"
                                      "    #2 0x5556 in main src/b.c:7:5\n"
                                      "    #3 0x5557 (/bin/fz+0x30) (BuildId: ab)\n"
                                      "allocated by thread T0 here:\n"
                                      "    #0 0x6000 in allocate src/c.c\n"
                                      "SUMMARY: AddressSanitizer: heap-buffer-overflow src/a.c:12:31 in inner\n"
                                      "a line that is no frame\n";

static bool stand_in_written(const char *path)
{
    return fuzz_write(path, text_of(stand_in_text)) && chmod(path, 0700) == 0;
}

static void rendering_holds(struct test_place *place)
{
    struct fuzz_setup setup;
    memset(&setup, 0, sizeof setup);
    setup.arena = place->arena;
    setup.work = place->directory;
    setup.symbolizer = fuzz_path(place->arena, place->directory, "symbolizer");
    char *raw = fuzz_path(place->arena, place->directory, "raw.txt");
    char *out = fuzz_path(place->arena, place->directory, "report.txt");
    struct text rendered = {"", 0};
    bool made = stand_in_written(setup.symbolizer) && fuzz_write(raw, text_of(raw_report));
    bool done = made && fuzz_symbolize(&setup, raw, out) && file_try_read(place->arena, out, &rendered) == 0;
    bool same = done && rendered.length == strlen(rendered_report) && memcmp(rendered.bytes, rendered_report, rendered.length) == 0;
    if (done && !same) {
        printf("# rendered:\n%.*s", (int)rendered.length, rendered.bytes);
    }
    report(place, same, "a report is rendered in the sanitizer's format: inlined frames numbered on, line and column 0 left out");
    const char *names[] = {"symbolizer", "raw.txt", "report.txt", "queries.txt", "answers.txt"};
    for (size_t i = 0; i < sizeof names / sizeof names[0]; i++) {
        unlink(fuzz_path(place->arena, place->directory, names[i]));
    }
}

static void environment_holds(struct test_place *place)
{
    char *outer[] = {"PATH=/usr/bin", "TMPDIR=/elsewhere", "ASAN_OPTIONS=detect_leaks=1", NULL};
    char **inner = fuzz_child_environment(place->arena, outer, "/work/scratch/tmp");
    bool same = strcmp(inner[0], "PATH=/usr/bin") == 0 && strcmp(inner[1], "ASAN_OPTIONS=detect_leaks=1:symbolize=0:suppressions=") == 0;
    same = same && strcmp(inner[2], "TMPDIR=/work/scratch/tmp") == 0 && inner[3] == NULL;
    report(place, same, "a fuzz process gets TMPDIR inside its scratch directory, in place of the outer one, and no suppressions file");
}

static char *fixture_path(struct test_place *place)
{
    static char own[path_bytes];
    ssize_t length = readlink("/proc/self/exe", own, sizeof own - 1);
    if (length <= 0) {
        return NULL;
    }
    own[length] = '\0';
    char *slash = strrchr(own, '/');
    *slash = '\0';
    return fuzz_path(place->arena, own, "entries_fixture");
}

static bool fixture_setup(struct test_place *place, const char *mode, struct fuzz_setup *setup)
{
    static struct fuzz_code code;
    static char *environment[] = {"PATH=/usr/bin:/bin", NULL};
    memset(setup, 0, sizeof *setup);
    setup->arena = place->arena;
    setup->binary = fixture_path(place);
    setup->binary_real = setup->binary;
    setup->work = fuzz_path(place->arena, place->directory, mode);
    setup->scratch = fuzz_path(place->arena, setup->work, "scratch");
    setup->environment = environment;
    setup->deadline_ms = fuzz_deadline_ms(fixture_seconds);
    setup->release_ms = strcmp(mode, "linger") == 0 ? linger_ms : fixture_release_ms;
    setup->runs = fixture_units;
    setup->code = &code;
    bool made = setup->binary != NULL && access(setup->binary, X_OK) == 0 && mkdir(setup->work, 0700) == 0 && mkdir(setup->scratch, 0700) == 0;
    setup->output_fd = made ? open("/dev/null", O_WRONLY | O_CLOEXEC) : -1;
    setup->raw_fd = setup->output_fd;
    return made && setup->output_fd >= 0 && fuzz_code_find(place->arena, setup->binary, &code);
}

static bool kept_unit(struct test_place *place, const struct fuzz_entries *entries, size_t index, const char *expected)
{
    struct text unit = {"", 0};
    bool read = index < entries->leaks && file_try_read(place->arena, entries->leak_paths[index], &unit) == 0;
    return read && unit.length == strlen(expected) && memcmp(unit.bytes, expected, unit.length) == 0;
}

static long starved_until;

static bool fixture_traced(struct test_place *place, const char *mode, struct fuzz_entries *entries, struct fuzz_outcome *outcome)
{
    static struct fuzz_setup setup;
    struct fuzz_trace_hooks hooks;
    const char *arguments[] = {NULL, mode, NULL};
    if (!fixture_setup(place, mode, &setup)) {
        return false;
    }
    arguments[0] = setup.binary;
    memset(entries, 0, sizeof *entries);
    entries->setup = &setup;
    entries->code = setup.code;
    entries->hang_limit_ms = strcmp(mode, "hang") == 0 ? hang_test_ms : strcmp(mode, "starved") == 0 ? starved_limit_ms : 0;
    setup.deadline_ms = strcmp(mode, "starved") == 0 ? starved_until : setup.deadline_ms;
    fuzz_entries_hooks(entries, &hooks);
    bool ran = fuzz_traced_run(&setup, arguments, &hooks, outcome);
    close(setup.output_fd);
    return ran && !entries->failed;
}

static void fixture_cleared(struct test_place *place, const char *mode, const struct fuzz_entries *entries)
{
    const char *work = fuzz_path(place->arena, place->directory, mode);
    for (size_t i = 0; i < entries->leaks; i++) {
        unlink(entries->leak_paths[i]);
    }
    const char *scratch = fuzz_path(place->arena, work, "scratch");
    rmdir(fuzz_path(place->arena, scratch, "tmp"));
    rmdir(scratch);
    rmdir(work);
}

static struct fuzz_tally settled(const struct fuzz_entries *entries, const struct fuzz_outcome *outcome)
{
    struct fuzz_tally tally;
    memset(&tally, 0, sizeof tally);
    tally.code = outcome->fate.kind == isolate_exited ? outcome->fate.code : -1;
    fuzz_exit_settle(entries, &tally);
    return tally;
}

static void plain_holds(struct test_place *place)
{
    static struct fuzz_entries entries;
    struct fuzz_outcome outcome;
    bool ran = fixture_traced(place, "plain", &entries, &outcome);
    bool clean = ran && entries.injected && settled(&entries, &outcome).code == 0;
    const char *counted = "the tracer counts each call of the entry point from libFuzzer's runner";
    report(place, ran && entries.counted == fixture_units, counted);
    report(place, clean && entries.released && !entries.lingered, "the run is let go at libFuzzer's exit callback, and ends");
    bool kept = entries.leaks == 2 && kept_unit(place, &entries, 0, "LEAK7") && kept_unit(place, &entries, 1, "LEAK40");
    report(place, clean && kept, "a leak check in the traced run answers no leak, and its unit is kept once for the replay alone");
    fixture_cleared(place, "plain", &entries);
}

static void linger_holds(struct test_place *place)
{
    static struct fuzz_entries entries;
    struct fuzz_outcome outcome;
    bool ran = fixture_traced(place, "linger", &entries, &outcome);
    bool ended = ran && entries.released && entries.injected && !entries.lingered && settled(&entries, &outcome).code == 0;
    report(place, ended, "code set to run after libFuzzer's exit callback does not run: the gate's own leak check ends the process");
    fixture_cleared(place, "linger", &entries);
}

static void tamper_holds(struct test_place *place, const char *mode, const char *what)
{
    static struct fuzz_entries entries;
    struct fuzz_outcome outcome;
    bool ran = fixture_traced(place, mode, &entries, &outcome);
    report(place, ran && entries.tampered, what);
    fixture_cleared(place, mode, &entries);
}

static void recheck_holds(struct test_place *place)
{
    static struct fuzz_entries entries;
    struct fuzz_outcome outcome;
    bool ran = fixture_traced(place, "recheck", &entries, &outcome);
    bool counted = ran && !entries.tampered && entries.counted == fixture_units + 1 && entries.lsan_depth == 0;
    report(place, counted, "libFuzzer's leak recheck runs the unit again with the leak checker off, and the run counts");
    fixture_cleared(place, "recheck", &entries);
}

static void exit_holds(struct test_place *place, const char *mode, bool injected, const char *what)
{
    static struct fuzz_entries entries;
    struct fuzz_outcome outcome;
    bool ran = fixture_traced(place, mode, &entries, &outcome);
    struct fuzz_tally tally = settled(&entries, &outcome);
    bool code = injected ? tally.code == gate_leak_exit : tally.code != 0;
    bool failed = code && tally.unchecked != injected && entries.injected == injected;
    report(place, ran && !entries.tampered && failed, what);
    fixture_cleared(place, mode, &entries);
}

static void exit_repeated(struct test_place *place, const char *mode, int code, const char *what)
{
    static struct fuzz_entries entries;
    struct fuzz_outcome outcome;
    int held = 0;
    for (int round = 0; round < exit_rounds; round++) {
        bool ran = fixture_traced(place, mode, &entries, &outcome);
        struct fuzz_tally tally = settled(&entries, &outcome);
        held += ran && entries.injected && !entries.tampered && tally.code == code && !tally.unchecked ? 1 : 0;
        fixture_cleared(place, mode, &entries);
    }
    report(place, held == exit_rounds, what);
}

static void hang_holds(struct test_place *place)
{
    static struct fuzz_entries entries;
    struct fuzz_outcome outcome;
    bool ran = fixture_traced(place, "hang", &entries, &outcome);
    bool unit = entries.unit_known && entries.unit_length == strlen("unit10") && memcmp(entries.unit, "unit10", entries.unit_length) == 0;
    bool hung = ran && entries.hung && !entries.released && entries.counted == hang_counted;
    report(place, hung && unit, "a call of the entry point that runs past its own time limit is a hang, and its unit is known");
    fixture_cleared(place, "hang", &entries);
}

static void starved_holds(struct test_place *place)
{
    static struct fuzz_entries entries;
    struct fuzz_outcome outcome;
    starved_until = processor_starved(true);
    bool ran = starved_until > 0 && fixture_traced(place, "starved", &entries, &outcome);
    processor_starved(false);
    bool walled = ran && !entries.hung && outcome.fate.kind == isolate_timed_out;
    report(place, walled, "a call that waits for a processor is not a hang: the run ends at its wall limit, the farm's failure");
    fixture_cleared(place, "starved", &entries);
}

static void own_timeout_holds(struct test_place *place)
{
    static struct fuzz_entries entries;
    struct fuzz_outcome outcome;
    bool ran = fixture_traced(place, "timeout", &entries, &outcome);
    struct fuzz_tally tally = settled(&entries, &outcome);
    fuzz_timeout_settle(&tally);
    bool internal = ran && tally.code == fuzz_timeout_exit && tally.stop == fuzz_stop_internal;
    report(place, internal, "libFuzzer's own timeout exit, which the gate's limits never let it reach, is the gate's internal fault");
    fixture_cleared(place, "timeout", &entries);
}

static void traced_hold(struct test_place *place)
{
    plain_holds(place);
    linger_holds(place);
    tamper_holds(place, "nested", "a call of the entry point through libFuzzer's runner while a call is open is tampering");
    tamper_holds(place, "selfcall", "a call of the entry point that is not libFuzzer's runner's is tampering");
    tamper_holds(place, "hooked", "a call of libFuzzer's runner that libFuzzer's own calls from main did not make is tampering");
    tamper_holds(place, "disguised", "a call from a function of a C file that has a name of libFuzzer is tampering");
    tamper_holds(place, "quiet", "a call of a sanitizer control that libFuzzer did not make is tampering");
    recheck_holds(place);
    tamper_holds(place, "tls", "a leak checker turned off in a thread's own state, without its control, is tampering");
    tamper_holds(place, "region", "a root region the leak checker scans, added without its control, is tampering");
    tamper_holds(place, "hookset", "an allocation hook that is not libFuzzer's, set without its control, is tampering");
    exit_holds(place, "leakexit", true, "the gate's own leak check at libFuzzer's exit finds a leak, and the run fails");
    exit_holds(place, "exitearly", false, "a process that ends before libFuzzer's exit callback has no leak verdict, and fails");
    exit_holds(place, "window", true, "a block the leak checker was told to skip while a call ran is checked at the exit, and the run fails");
    exit_repeated(place, "held", 0, "at the exit every other thread is stopped before the check, and stays, still, with its stack (50 runs)");
    exit_repeated(place, "racer", gate_leak_exit, "a thread that marks a block to be skipped is stopped before the marks are cleared (50 runs)");
    hang_holds(place);
    starved_holds(place);
    own_timeout_holds(place);
}

static void count_holds(struct test_place *place, const char *mode, long runs, const char *what)
{
    static struct fuzz_entries entries;
    struct fuzz_outcome outcome;
    bool ran = fixture_traced(place, mode, &entries, &outcome);
    struct fuzz_count count = fuzz_entries_count(&entries);
    bool expected = runs < 0 ? !count.read : count.read && count.runs == (unsigned long)runs;
    report(place, ran && expected, what);
    fixture_cleared(place, mode, &entries);
}

static void replay_holds(struct test_place *place)
{
    static struct fuzz_entry kept[replay_files];
    static const char *const names[] = {"seed-a", "seed-b", "seed-c"};
    static struct fuzz_entries none;
    struct fuzz_setup setup;
    struct fuzz_tally tally;
    struct fuzz_corpus corpus = {kept, replay_files, NULL, 0, NULL};
    memset(&tally, 0, sizeof tally);
    bool made = fixture_setup(place, "replay", &setup);
    for (size_t i = 0; made && i < replay_files; i++) {
        kept[i].copy = fuzz_path(place->arena, setup.scratch, names[i]);
        made = stand_in_written(kept[i].copy);
    }
    fuzz_replay(&setup, &corpus, &tally);
    close(setup.output_fd);
    report(place, made && tally.replayed == replay_files && !tally.replay_phase, "the count of replayed seeds is the supervisor's, whatever the run prints");
    for (size_t i = 0; i < replay_files; i++) {
        unlink(kept[i].copy);
    }
    fixture_cleared(place, "replay", &none);
}

static void counts_hold(struct test_place *place)
{
    count_holds(place, "plain", fixture_units, "libFuzzer's own count, read at its exit callback, agrees with the tracer's");
    count_holds(place, "fewer", fixture_units - 1, "where libFuzzer's own count is lower than the tracer's, the lower one counts");
    count_holds(place, "more", fixture_units, "where libFuzzer's own count is higher than the tracer's, the tracer's counts");
    count_holds(place, "layout", 0, "without libFuzzer's own count (its budget option is not the budget) a clean run counts 0 runs");
    replay_holds(place);
}

static bool place_open
(struct test_place *place)
{
    const char *base = getenv("TMPDIR");
    snprintf(place->directory, sizeof place->directory, "%s/fuzz_test.XXXXXX", base != NULL && base[0] != '\0' ? base : "/tmp");
    return mkdtemp(place->directory) != NULL && chdir(place->directory) == 0;
}

int main(void)
{
    struct arena arena;
    arena_open(&arena);
    static struct test_place place;
    place.arena = &arena;
    if (!place_open(&place)) {
        fprintf(stderr, "fuzz_test: no temporary directory\n");
        return 2;
    }
    digests_hold(&place);
    place.failures += elf_case_failures(&arena, place.directory);
    rendering_holds(&place);
    environment_holds(&place);
    traced_hold(&place);
    counts_hold(&place);
    place.failures += own_time_failures(&arena, place.directory);
    place.failures += growth_failures(&arena, place.directory);
    rmdir(place.directory);
    printf("Result: %s\n", place.failures == 0 ? "PASS" : "FAIL");
    arena_close(&arena);
    return place.failures == 0 ? 0 : 1;
}
