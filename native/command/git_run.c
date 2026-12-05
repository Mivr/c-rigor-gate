#include "git_run.h"

#include "buffer.h"
#include "layout_text.h"
#include "native_text.h"
#include "pyrepr.h"
#include "structure_spelling.h"

#include <string.h>

enum { GIT_TIMEOUT_SECONDS = 120, COMMIT_LENGTH = 40, SHOWN_WORDS = 2 };

const char *const git_environment[] = {"LC_ALL=C",
                                                "GIT_CONFIG_GLOBAL=/dev/null",
                                                "GIT_CONFIG_NOSYSTEM=1",
                                                "GIT_TERMINAL_PROMPT=0",
                                                "GIT_NO_REPLACE_OBJECTS=1",
                                                "GIT_NO_LAZY_FETCH=1",
                                                "GIT_GRAFT_FILE=/dev/null",
                                                NULL};
static const char *const fixed_words[] = {"git", "--literal-pathspecs",         "-c", "core.fsmonitor=false",
                                          "-c",  "core.hooksPath=/dev/null", "-C"};

enum { FIXED_WORDS = 7 };

bool git_call(const struct git *git, struct git_words words, const struct text *input, struct child_result *result)
{
    struct text *arguments = arena_allocate(git->arena, (FIXED_WORDS + 1 + words.count) * sizeof *arguments);
    for (size_t i = 0; i < FIXED_WORDS; i++) {
        arguments[i] = text_of(fixed_words[i]);
    }
    arguments[FIXED_WORDS] = text_of(git->repository);
    memcpy(arguments + FIXED_WORDS + 1, words.items, words.count * sizeof *arguments);
    struct child_call call = {arguments, FIXED_WORDS + 1 + words.count, FIXED_WORDS, git_environment, input, GIT_TIMEOUT_SECONDS, NULL, 0};
    return child_run_or_refuse(git->arena, &call, result, git->failure);
}

static bool refuse_code(const struct git *git, struct git_words words, const struct child_result *result)
{
    struct buffer message;
    buffer_start(&message, git->arena);
    buffer_add_string(&message, "git");
    for (size_t i = 0; i < words.count && i < SHOWN_WORDS; i++) {
        buffer_add_byte(&message, ' ');
        buffer_add_text(&message, words.items[i]);
    }
    buffer_add_string(&message, " failed (");
    buffer_add_signed(&message, result->code);
    buffer_add_string(&message, "): ");
    buffer_add_text(&message, spelling_strip(layout_replaced(git->arena, result->errors), true));
    return failure_raise(git->failure, "InternalError", buffer_text(&message));
}

bool git_output(const struct git *git, struct git_words words, struct text *output)
{
    struct child_result result;
    if (!git_call(git, words, NULL, &result)) {
        return false;
    }
    *output = result.output;
    return result.code == 0 || refuse_code(git, words, &result);
}

bool git_yes_no(const struct git *git, struct git_words words, bool *answer)
{
    struct child_result result;
    if (!git_call(git, words, NULL, &result)) {
        return false;
    }
    *answer = result.code == 0;
    return result.code == 0 || result.code == 1 || refuse_code(git, words, &result);
}

bool git_is_commit_id(struct text value)
{
    for (size_t i = 0; i < value.length; i++) {
        char letter = value.bytes[i];
        if (!((letter >= '0' && letter <= '9') || (letter >= 'a' && letter <= 'f'))) {
            return false;
        }
    }
    return value.length == COMMIT_LENGTH;
}

static struct text with_suffix(struct arena *arena, struct text value, const char *suffix)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_text(&out, value);
    buffer_add_string(&out, suffix);
    return buffer_text(&out);
}

static bool is_ascii_space(unsigned char byte)
{
    return byte == ' ' || (byte >= '\t' && byte <= '\r') || (byte >= 0x1C && byte <= 0x1F);
}

static struct text without_ascii_space(struct text raw)
{
    while (raw.length > 0 && is_ascii_space((unsigned char)raw.bytes[0])) {
        raw.bytes++;
        raw.length--;
    }
    while (raw.length > 0 && is_ascii_space((unsigned char)raw.bytes[raw.length - 1])) {
        raw.length--;
    }
    return raw;
}

static bool refuse_revision(const struct git *git, const char *revision)
{
    struct buffer message;
    buffer_start(&message, git->arena);
    buffer_add_string(&message, "git returned an odd commit id for ");
    pyrepr_text(&message, native_text_decode(git->arena, revision));
    return failure_raise(git->failure, "InternalError", buffer_text(&message));
}

bool git_resolve_commit(const struct git *git, const char *revision, struct text *commit)
{
    struct text words[] = {text_of("rev-parse"), text_of("--verify"), text_of("--quiet"), text_of("--end-of-options"),
                           with_suffix(git->arena, text_of(revision), "^{commit}")};
    struct text output;
    if (!git_output(git, (struct git_words){words, sizeof words / sizeof words[0]}, &output)) {
        return false;
    }
    *commit = without_ascii_space(output);
    return git_is_commit_id(*commit) || refuse_revision(git, revision);
}

bool git_merge_base(const struct git *git, struct text base, struct text head, struct text *commit)
{
    struct text words[] = {text_of("merge-base"), base, head};
    struct child_result result;
    if (!git_call(git, (struct git_words){words, 3}, NULL, &result)) {
        return false;
    }
    struct buffer message;
    buffer_start(&message, git->arena);
    if (result.code != 0) {
        buffer_add_string(&message, "no merge base between ");
        buffer_add_text(&message, base);
        buffer_add_string(&message, " and ");
        buffer_add_text(&message, head);
        return failure_raise(git->failure, "InternalError", buffer_text(&message));
    }
    *commit = without_ascii_space(result.output);
    return git_is_commit_id(*commit) || failure_raise(git->failure, "InternalError", text_of("git returned an odd merge base"));
}

bool git_commit_exists(const struct git *git, struct text commit, bool *exists)
{
    struct text words[] = {text_of("cat-file"), text_of("-e"), with_suffix(git->arena, commit, "^{commit}")};
    struct child_result result;
    if (!git_call(git, (struct git_words){words, 3}, NULL, &result)) {
        return false;
    }
    *exists = result.code == 0;
    return true;
}

bool git_is_ancestor(const struct git *git, struct text ancestor, struct text head, bool *answer)
{
    struct text words[] = {text_of("merge-base"), text_of("--is-ancestor"), ancestor, head};
    return git_yes_no(git, (struct git_words){words, 4}, answer);
}
