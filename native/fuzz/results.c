#define _POSIX_C_SOURCE 200809L

#include "supervise.h"

#include "buffer.h"
#include "file_io.h"
#include "sha256.h"

#include <fcntl.h>
#include <glob.h>
#include <string.h>
#include <unistd.h>

enum { verdict_bytes = 32, milliseconds = 1000 };

struct reproducer {
    const char *name;
    struct text contents;
};

static const char *const artifact_kinds[] = {"crash-*", "timeout-*", "oom-*", "leak-*"};

static bool write_named(const struct fuzz_setup *setup, const char *name, struct text contents)
{
    int descriptor = open(fuzz_path(setup->arena, setup->work, name), O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0644);
    bool written = descriptor >= 0 && file_write_all(descriptor, contents);
    return descriptor >= 0 && close(descriptor) == 0 && written;
}

static bool timed_out(const struct fuzz_setup *setup, const struct fuzz_tally *tally)
{
    return tally->budget_ms >= (long)setup->seconds * 1000L;
}

static bool passed(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally)
{
    bool clean = tally->budget_ran && !tally->replay_phase && tally->code == 0 && corpus->unnamed == 0 && !tally->tampered;
    bool done = tally->count.read && (tally->count.runs >= setup->runs || timed_out(setup, tally));
    return clean && tally->grown > 0 && tally->reached_new && done;
}

static bool first_artifact(const struct fuzz_setup *setup, struct reproducer *found)
{
    bool any = false;
    for (size_t i = 0; i < sizeof artifact_kinds / sizeof artifact_kinds[0] && !any; i++) {
        glob_t matches;
        memset(&matches, 0, sizeof matches);
        if (glob(fuzz_path(setup->arena, setup->scratch, artifact_kinds[i]), 0, NULL, &matches) == 0) {
            const char *slash = strrchr(matches.gl_pathv[0], '/');
            found->name = arena_copy(setup->arena, slash + 1, strlen(slash + 1));
            any = file_try_read(setup->arena, matches.gl_pathv[0], &found->contents) == 0;
        }
        globfree(&matches);
    }
    return any;
}

static void unit_reproducer(const struct fuzz_setup *setup, const char *unit, struct reproducer *found)
{
    found->name = fuzz_joined(setup->arena, "unit-", strrchr(unit, '/') + 1, "");
    if (file_try_read(setup->arena, unit, &found->contents) != 0) {
        found->contents = (struct text){"", 0};
    }
}

static void find_reproducer(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally, struct reproducer *found)
{
    found->name = NULL;
    found->contents = (struct text){"", 0};
    bool artifact = first_artifact(setup, found);
    if (artifact && (found->contents.length > 0 || tally->unit == NULL)) {
        return;
    }
    if (tally->unit != NULL) {
        unit_reproducer(setup, tally->unit, found);
        return;
    }
    if (!tally->replay_phase) {
        return;
    }
    const struct fuzz_entry *entry = &corpus->entries[tally->failed];
    found->name = fuzz_joined(setup->arena, "corpus-", entry->sha, "");
    if (file_try_read(setup->arena, entry->copy, &found->contents) != 0) {
        found->contents = (struct text){"", 0};
    }
}

static unsigned long runs_done(const struct fuzz_tally *tally)
{
    return tally->replay_phase ? 0 : tally->count.runs;
}

static struct text stats_line(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally, const struct reproducer *found)
{
    struct buffer line;
    buffer_start(&line, setup->arena);
    buffer_add_string(&line, "{\"corpus_files\":");
    buffer_add_unsigned(&line, corpus->count);
    buffer_add_string(&line, tally->replay_phase ? ",\"phase\":\"replay\",\"replayed\":" : ",\"phase\":\"budget\",\"replayed\":");
    buffer_add_unsigned(&line, tally->replayed);
    buffer_add_string(&line, ",\"reproducer_sha256\":\"");
    if (found->name != NULL) {
        buffer_add_text(&line, sha256_text(setup->arena, found->contents));
    }
    buffer_add_string(&line, "\",\"runs_done\":");
    buffer_add_unsigned(&line, runs_done(tally));
    buffer_add_string(&line, tally->tampered ? ",\"tamper\":true" : "");
    buffer_add_string(&line, tally->unit_timeout ? ",\"timeout\":true}\n" : "}\n");
    return buffer_text(&line);
}

static struct text replayed_lines(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally)
{
    struct buffer lines;
    buffer_start(&lines, setup->arena);
    for (size_t i = 0; i < tally->replayed; i++) {
        buffer_add_string(&lines, corpus->entries[i].sha);
        buffer_add_byte(&lines, '\n');
    }
    return buffer_text(&lines);
}

static void add_line(struct buffer *notes, bool wanted, const char *line)
{
    if (wanted) {
        buffer_add_string(notes, line);
        buffer_add_byte(notes, '\n');
    }
}

static const char *number(const struct fuzz_setup *setup, unsigned long value)
{
    struct buffer digits;
    buffer_start(&digits, setup->arena);
    buffer_add_unsigned(&digits, value);
    buffer_add_byte(&digits, '\0');
    return digits.bytes;
}

static const char *joined(const struct fuzz_setup *setup, const char *first, const char *second, const char *third)
{
    return fuzz_joined(setup->arena, first, second, third);
}

static void time_line(const struct fuzz_setup *setup, const struct fuzz_tally *tally, bool budget_clean, struct buffer *notes)
{
    bool short_run = budget_clean && tally->count.read && tally->count.runs < setup->runs;
    const char *out_of = joined(setup, " of ", number(setup, setup->runs), " runs");
    const char *after = joined(setup, number(setup, setup->seconds), " s after ", number(setup, tally->count.runs));
    add_line(notes, short_run && timed_out(setup, tally), joined(setup, "time: the budget stopped at the limit of ", after, out_of));
    const char *before = joined(setup, "runs: the budget ended after ", number(setup, tally->count.runs), out_of);
    const char *line = joined(setup, before, ", before its time limit of ", joined(setup, number(setup, setup->seconds), " s; a pass needs all of them", ""));
    add_line(notes, short_run && !timed_out(setup, tally), line);
}

static void timeout_line(const struct fuzz_setup *setup, const struct fuzz_tally *tally, struct buffer *notes)
{
    const char *where = tally->budget_hang ? " s; in the budget it ran " : " s; in a replay it ran ";
    const char *own = joined(setup, "timeout: a unit ran past the limit of ", number(setup, fuzz_unit_seconds), where);
    const char *seconds = number(setup, (unsigned long)tally->unit_own_ms / milliseconds);
    const char *line = joined(setup, own, seconds, " s of its own time (the clock less its waits for a processor)");
    add_line(notes, tally->unit_timeout, line);
    add_line(notes, tally->budget_hang && tally->unit == NULL, "timeout: the unit that hung could not be read; the run has no reproducer");
}

static void seeds_line(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, struct buffer *notes)
{
    const char *example = joined(setup, " file(s) of a seed directory of this package are not in corpus, for example ", corpus->first_unnamed, "");
    const char *line = joined(setup, "seeds: ", number(setup, corpus->unnamed), example);
    add_line(notes, corpus->unnamed > 0, joined(setup, line, ": the budget did not run; list every one (docs/fuzz.md)", ""));
}

static struct text notes_text(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally, const char *verdict)
{
    struct buffer notes;
    buffer_start(&notes, setup->arena);
    bool budget_clean = tally->budget_ran && tally->code == 0;
    add_line(&notes, true, joined(setup, joined(setup, "fuzz: -seed=1 -runs=", number(setup, setup->runs), " verdict: "), verdict, ""));
    const char *files = joined(setup, " of ", number(setup, corpus->count), " corpus files");
    add_line(&notes, corpus->count > 0, joined(setup, "replay: ", number(setup, tally->replayed), files));
    time_line(setup, tally, budget_clean, &notes);
    seeds_line(setup, corpus, &notes);
    timeout_line(setup, tally, &notes);
    add_line(&notes, budget_clean && tally->grown == 0, "corpus: the budget added no unit to it; a pass needs at least one");
    add_line(&notes, budget_clean && !tally->released, "runs: the run did not end through libFuzzer's exit, so its runs were not counted to the end");
    const char *tamper = "tamper: libFuzzer's entry point or a sanitizer control was called other than through libFuzzer's own calls,"
                         " or the leak checker's state was changed";
    add_line(&notes, tally->tampered, tamper);
    add_line(&notes, tally->unchecked, "leak: the run ended without the gate's own leak check at libFuzzer's exit, so it has no leak verdict");
    add_line(&notes, tally->lingered, "runs: the target went on after libFuzzer's exit; the supervisor stopped it, and its runs do not count");
    add_line(&notes, tally->unit != NULL && tally->budget_ran && !tally->unit_timeout, "leak: a unit of the budget leaks memory when it runs alone");
    bool none_new = budget_clean && tally->grown > 0 && tally->count.read && !tally->reached_new;
    add_line(&notes, none_new, "corpus: no unit the budget added reaches code of the product that an empty input does not; a pass needs one that does");
    return buffer_text(&notes);
}

bool fuzz_results_write(const struct fuzz_setup *setup, const struct fuzz_corpus *corpus, const struct fuzz_tally *tally)
{
    char verdict[verdict_bytes];
    struct reproducer found = {NULL, {"", 0}};
    bool pass = passed(setup, corpus, tally);
    snprintf(verdict, sizeof verdict, "fail rc=%d", tally->code);
    if (pass) {
        snprintf(verdict, sizeof verdict, "pass");
    }
    if (!pass) {
        find_reproducer(setup, corpus, tally, &found);
    }
    struct buffer notes;
    buffer_start(&notes, setup->arena);
    buffer_add_text(&notes, notes_text(setup, corpus, tally, verdict));
    const char *named = found.name != NULL ? found.name : "";
    add_line(&notes, found.name != NULL, joined(setup, "reproducer: ", named, " (the crash output; feed it to the fuzz binary to replay)"));
    bool written = write_named(setup, "verdict", buffer_wrapped(setup->arena, "", text_of(verdict), "\n"));
    written = write_named(setup, "stats.json", stats_line(setup, corpus, tally, &found)) && written;
    written = write_named(setup, "crash", found.contents) && written;
    written = write_named(setup, "replayed.txt", replayed_lines(setup, corpus, tally)) && written;
    return write_named(setup, "notes.txt", buffer_text(&notes)) && written;
}

bool fuzz_results_unavailable(const struct fuzz_setup *setup, const char *why, int error)
{
    struct buffer line;
    buffer_start(&line, setup->arena);
    buffer_add_string(&line, "{\"probe\":\"unavailable\",\"errno\":");
    buffer_add_signed(&line, error);
    buffer_add_string(&line, ",\"why\":\"");
    buffer_add_string(&line, why);
    buffer_add_string(&line, "\"}\n");
    struct text empty = {"", 0};
    bool written = write_named(setup, "stats.json", buffer_text(&line)) && write_named(setup, "verdict", text_of("unavailable\n"));
    written = written && write_named(setup, "crash", empty) && write_named(setup, "replayed.txt", empty);
    struct text note = buffer_wrapped(setup->arena, "fuzz: the run could not be supervised (", text_of(why), "): the farm's failure, not the product's\n");
    return written && write_named(setup, "notes.txt", note);
}
