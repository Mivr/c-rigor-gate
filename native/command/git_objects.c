#include "git_objects.h"

#include "ascii_text.h"
#include "buffer.h"
#include "layout_text.h"
#include "pytext.h"
#include "structure_spelling.h"

struct batch {
    const struct git *git;
    struct text raw;
    size_t offset;
};

static bool refuse(const struct git *git, const char *before, struct text blob, const char *after)
{
    struct buffer message;
    buffer_start(&message, git->arena);
    buffer_add_string(&message, before);
    buffer_add_text(&message, blob);
    buffer_add_string(&message, after);
    return failure_raise(git->failure, "InternalError", buffer_text(&message));
}

static bool parse_entry(const struct git *git, struct text item, struct git_entry *entry)
{
    enum { TREE_FIELDS = 3 };
    size_t separator = text_find(item, text_of("\t"), 0);
    struct list fields = pytext_split_on(git->arena, text_slice(item, 0, separator), ' ');
    if (separator == item.length || fields.count != TREE_FIELDS) {
        return refuse(git, "odd ls-tree entry", text_of(""), "");
    }
    *entry = (struct git_entry){list_text(&fields, 0), list_text(&fields, 1), list_text(&fields, 2), text_from(item, separator + 1)};
    struct pyaccess access = {git->arena, git->failure};
    return ascii_require(access, entry->mode) && ascii_require(access, entry->kind) && ascii_require(access, entry->blob);
}

bool git_list_tree(const struct git *git, struct text commit, struct git_entries *entries)
{
    struct text words[] = {text_of("ls-tree"), text_of("-r"), text_of("-z"), text_of("--full-tree"), commit};
    struct text raw;
    if (!git_output(git, (struct git_words){words, sizeof words / sizeof words[0]}, &raw)) {
        return false;
    }
    struct list items = pytext_split_on(git->arena, raw, '\0');
    entries->items = arena_allocate(git->arena, (items.count + 1) * sizeof *entries->items);
    entries->count = 0;
    for (size_t i = 0; i < items.count; i++) {
        struct text item = list_text(&items, i);
        if (item.length != 0 && !parse_entry(git, item, &entries->items[entries->count++])) {
            return false;
        }
    }
    return true;
}

static bool parse_size(struct text digits, size_t limit, size_t *size)
{
    *size = 0;
    for (size_t i = 0; i < digits.length; i++) {
        if (digits.bytes[i] < '0' || digits.bytes[i] > '9') {
            return false;
        }
        size_t next = *size * 10 + (size_t)(digits.bytes[i] - '0');
        *size = next > limit ? limit + 1 : next;
    }
    return digits.length > 0;
}

static bool read_header(struct batch *batch, struct text blob, size_t *size)
{
    enum { BATCH_FIELDS = 3 };
    size_t end = text_find(batch->raw, text_of("\n"), batch->offset);
    struct list fields = pytext_split_on(batch->git->arena, text_slice(batch->raw, batch->offset, end), ' ');
    if (end == batch->raw.length || fields.count != BATCH_FIELDS || !text_equal(list_text(&fields, 0), blob) ||
        !text_is(list_text(&fields, 1), "blob") || !parse_size(list_text(&fields, 2), batch->raw.length, size)) {
        return refuse(batch->git, "git cat-file has no blob ", blob, "");
    }
    batch->offset = end + 1;
    return true;
}

static bool read_content(struct batch *batch, struct text blob, struct text *content)
{
    size_t size = 0;
    if (!read_header(batch, blob, &size)) {
        return false;
    }
    if (size >= batch->raw.length - batch->offset || batch->raw.bytes[batch->offset + size] != '\n') {
        return refuse(batch->git, "git cat-file --batch cut blob ", blob, " short");
    }
    *content = text_slice(batch->raw, batch->offset, batch->offset + size);
    batch->offset += size + 1;
    return true;
}

static bool run_batch(const struct git *git, struct text request, struct text *raw)
{
    struct text words[] = {text_of("cat-file"), text_of("--batch")};
    struct child_result result;
    if (!git_call(git, (struct git_words){words, 2}, &request, &result)) {
        return false;
    }
    *raw = result.output;
    if (result.code == 0) {
        return true;
    }
    struct buffer message;
    buffer_start(&message, git->arena);
    buffer_add_string(&message, "git cat-file --batch failed (");
    buffer_add_signed(&message, result.code);
    buffer_add_string(&message, "): ");
    buffer_add_text(&message, spelling_strip(layout_replaced(git->arena, result.errors), true));
    return failure_raise(git->failure, "InternalError", buffer_text(&message));
}

bool git_read_blobs(const struct git *git, const struct text *blobs, size_t count, struct text *contents)
{
    struct buffer request;
    struct batch batch = {git, text_of(""), 0};
    buffer_start(&request, git->arena);
    buffer_add(&request, "", 0);
    for (size_t i = 0; i < count; i++) {
        if (!ascii_encodable((struct pyaccess){git->arena, git->failure}, blobs[i])) {
            return false;
        }
        buffer_add_text(&request, blobs[i]);
        buffer_add_byte(&request, '\n');
    }
    if (!run_batch(git, buffer_text(&request), &batch.raw)) {
        return false;
    }
    for (size_t i = 0; i < count; i++) {
        if (!read_content(&batch, blobs[i], &contents[i])) {
            return false;
        }
    }
    return batch.offset == batch.raw.length || refuse(git, "git cat-file --batch returned more than was asked", text_of(""), "");
}
