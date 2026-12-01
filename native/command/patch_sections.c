#include "patch_sections.h"

#include "buffer.h"
#include "pyrepr.h"

#include <string.h>

static const char marker[] = "diff --git ";
static const char escaped_bytes[] = "\a\b\t\n\v\f\r\"\\";
static const char escaped_names[] = "abtnvfr\"\\";

static bool refuse(const struct git *git, const char *message)
{
    return failure_raise(git->failure, "InternalError", text_of(message));
}

static bool is_plain(char byte)
{
    return byte >= ' ' && byte < '\x7f' && byte != '"' && byte != '\\';
}

static void add_quoted_byte(struct buffer *out, char byte)
{
    const char *escape = byte == '\0' ? NULL : strchr(escaped_bytes, byte);
    if (is_plain(byte)) {
        buffer_add_byte(out, byte);
        return;
    }
    buffer_add_byte(out, '\\');
    if (escape != NULL) {
        buffer_add_byte(out, escaped_names[escape - escaped_bytes]);
        return;
    }
    for (int shift = 6; shift >= 0; shift -= 3) {
        buffer_add_byte(out, (char)('0' + (((unsigned char)byte >> shift) & 7)));
    }
}

static void add_quoted(struct buffer *out, char side, struct text path)
{
    bool plain = true;
    for (size_t i = 0; i < path.length; i++) {
        plain = plain && is_plain(path.bytes[i]);
    }
    buffer_add_string(out, plain ? "" : "\"");
    buffer_add_byte(out, side);
    buffer_add_byte(out, '/');
    for (size_t i = 0; i < path.length; i++) {
        add_quoted_byte(out, path.bytes[i]);
    }
    buffer_add_string(out, plain ? "" : "\"");
}

static struct text header_of(struct arena *arena, struct text path)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_string(&out, marker);
    add_quoted(&out, 'a', path);
    buffer_add_byte(&out, ' ');
    add_quoted(&out, 'b', path);
    return buffer_text(&out);
}

static void split_lines(struct arena *arena, struct text patch, struct patch_sections *sections)
{
    sections->lines = pytext_split_on(arena, patch, '\n');
    if (list_text(&sections->lines, sections->lines.count - 1).length == 0) {
        sections->lines.count--;
    }
}

static bool cut(const struct git *git, struct patch_sections *sections)
{
    struct list found = {NULL, 0, 0};
    for (size_t i = 0; i < sections->lines.count; i++) {
        if (text_starts_with(list_text(&sections->lines, i), text_of(marker))) {
            struct patch_section *section = list_add(git->arena, &found, sizeof *section);
            *section = (struct patch_section){i, i};
        } else if (found.count == 0) {
            return refuse(git, "git diff printed text before its first diff --git line");
        }
        ((struct patch_section *)found.items)[found.count - 1].end = i + 1;
    }
    sections->items = found.items;
    sections->count = found.count;
    return true;
}

static struct patch_owner take(const struct patch_sections *sections, size_t first, struct text header)
{
    struct patch_owner owner = {first, 0};
    while (first + owner.count < sections->count && text_equal(list_text(&sections->lines, sections->items[first + owner.count].start), header)) {
        owner.count++;
    }
    return owner;
}

static bool refuse_path(const struct git *git, struct text path)
{
    struct buffer message;
    buffer_start(&message, git->arena);
    buffer_add_string(&message, "git diff has no section for ");
    pyrepr_bytes(&message, path);
    return failure_raise(git->failure, "InternalError", buffer_text(&message));
}

bool patch_sections_find(const struct git *git, struct text patch, const struct git_changes *changes, struct patch_sections *sections)
{
    size_t next = 0;
    split_lines(git->arena, patch, sections);
    if (!cut(git, sections)) {
        return false;
    }
    sections->owners = arena_allocate(git->arena, (changes->count + 1) * sizeof *sections->owners);
    for (size_t i = 0; i < changes->count; i++) {
        sections->owners[i] = take(sections, next, header_of(git->arena, changes->items[i].path));
        next += sections->owners[i].count;
        if (sections->owners[i].count == 0) {
            return refuse_path(git, changes->items[i].path);
        }
    }
    return next == sections->count || refuse(git, "git diff printed a section for no changed path");
}
