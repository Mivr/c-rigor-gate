#include "git_diff.h"

#include "ascii_text.h"
#include "buffer.h"
#include "pyrepr.h"
#include "pytext.h"

#include <string.h>

enum { DIFF_FIELDS = 5, OWN_WORDS = 8 };

static bool refuse(const struct git *git, const char *message)
{
    return failure_raise(git->failure, "InternalError", text_of(message));
}

static bool refuse_count(const struct git *git, size_t count)
{
    struct buffer message;
    buffer_start(&message, git->arena);
    buffer_add_string(&message, "diff entry has ");
    buffer_add_unsigned(&message, count);
    buffer_add_string(&message, " fields");
    return failure_raise(git->failure, "InternalError", buffer_text(&message));
}

static bool refuse_status(const struct git *git, struct text status)
{
    struct buffer message;
    buffer_start(&message, git->arena);
    buffer_add_string(&message, "unexpected diff status ");
    pyrepr_text(&message, status);
    return failure_raise(git->failure, "InternalError", buffer_text(&message));
}

static bool is_known_status(struct text status)
{
    return status.length == 1 && strchr("ADMT", status.bytes[0]) != NULL;
}

static bool parse_entry(const struct git *git, struct text meta, struct git_changed *changed)
{
    if (!text_starts_with(meta, text_of(":"))) {
        return refuse(git, "diff entry does not start with ':'");
    }
    struct list fields = pytext_split_on(git->arena, text_from(meta, 1), ' ');
    if (fields.count != DIFF_FIELDS) {
        return refuse_count(git, fields.count);
    }
    struct text *const targets[] = {&changed->old_mode, &changed->new_mode, &changed->old_blob, &changed->new_blob, &changed->status};
    for (size_t i = 0; i < DIFF_FIELDS; i++) {
        *targets[i] = ascii_replaced(git->arena, list_text(&fields, i));
    }
    return is_known_status(changed->status) || refuse_status(git, changed->status);
}

static bool parse_changes(const struct git *git, struct text raw, struct git_changes *changes)
{
    struct list tokens = pytext_split_on(git->arena, raw, '\0');
    size_t count = tokens.count - 1;
    if (list_text(&tokens, count).length != 0) {
        return refuse(git, "diff output does not end with NUL");
    }
    if (count % 2 != 0) {
        return refuse(git, "diff output has an unpaired token");
    }
    changes->items = arena_allocate(git->arena, (count + 1) * sizeof *changes->items);
    for (changes->count = 0; changes->count < count / 2; changes->count++) {
        struct git_changed *changed = &changes->items[changes->count];
        changed->path = list_text(&tokens, 2 * changes->count + 1);
        if (!parse_entry(git, list_text(&tokens, 2 * changes->count), changed)) {
            return false;
        }
    }
    return true;
}

static bool diff_output(const struct git *git, struct git_words own, struct git_range range, struct text *output)
{
    struct text words[] = {{NULL, 0}, {NULL, 0}, {NULL, 0}, {NULL, 0}, {NULL, 0}, {NULL, 0}, {NULL, 0}, {NULL, 0},
                           text_of("--no-renames"), text_of("--no-ext-diff"), text_of("--no-textconv"), text_of("--ignore-submodules=none"),
                           text_of("--no-relative"), text_of("--full-index"), range.base, range.head, text_of("--")};
    struct text *first = words + OWN_WORDS - own.count;
    memcpy(first, own.items, own.count * sizeof *first);
    return git_output(git, (struct git_words){first, own.count + sizeof words / sizeof words[0] - OWN_WORDS}, output);
}

bool git_raw_changes(const struct git *git, struct git_range range, struct git_changes *changes)
{
    const struct text own[] = {text_of("diff"), text_of("--raw"), text_of("-z"), text_of("--no-abbrev")};
    struct text raw;
    return diff_output(git, (struct git_words){own, sizeof own / sizeof own[0]}, range, &raw) && parse_changes(git, raw, changes);
}

bool git_full_patch(const struct git *git, struct git_range range, struct text *patch)
{
    const struct text own[] = {text_of("-c"), text_of("core.quotePath=true"), text_of("diff"), text_of("-U0"),
                               text_of("--no-color"), text_of("--text"), text_of("--src-prefix=a/"), text_of("--dst-prefix=b/")};
    return diff_output(git, (struct git_words){own, sizeof own / sizeof own[0]}, range, patch);
}
