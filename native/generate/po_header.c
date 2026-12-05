#include "po_header.h"

#include "po_error.h"
#include "pytext.h"
#include "utf8.h"

static bool is_content_type(struct text line)
{
    static const char wanted[] = "content-type:";
    for (size_t i = 0; wanted[i] != '\0'; i++) {
        char byte = i < line.length ? line.bytes[i] : '\0';
        if ((byte >= 'A' && byte <= 'Z' ? (char)(byte - 'A' + 'a') : byte) != wanted[i]) {
            return false;
        }
    }
    return true;
}

static size_t charset_key_length(struct text line, size_t start)
{
    static const char wanted[] = "charset=";
    size_t offset = start;
    for (size_t i = 0; wanted[i] != '\0'; i++) {
        bool long_letter = wanted[i] == 's' && text_starts_with(text_from(line, offset), text_of("\xC5\xBF"));
        char byte = offset < line.length ? line.bytes[offset] : '\0';
        bool same = (byte >= 'A' && byte <= 'Z' ? (char)(byte - 'A' + 'a') : byte) == wanted[i];
        if (!same && !long_letter) {
            return 0;
        }
        offset += long_letter ? 2 : 1;
    }
    return offset - start;
}

static size_t charset_length(struct text line, size_t start)
{
    size_t offset = start;
    while (offset < line.length && line.bytes[offset] != ';') {
        size_t length = 1;
        if (utf8_is_python_space(utf8_decode(line, offset, &length))) {
            break;
        }
        offset += length;
    }
    return offset - start;
}

static struct text charset_of(struct text line)
{
    for (size_t start = 0; start < line.length; start++) {
        size_t key = charset_key_length(line, start);
        size_t length = key > 0 ? charset_length(line, start + key) : 0;
        if (length > 0) {
            return text_slice(line, start + key, start + key + length);
        }
    }
    return text_of("UTF-8");
}

static bool is_utf8_name(struct text charset)
{
    static const char upper[] = "UTF-8";
    static const char lower[] = "utf-8";
    bool same = charset.length == sizeof upper - 1;
    for (size_t i = 0; same && i < charset.length; i++) {
        same = charset.bytes[i] == upper[i] || charset.bytes[i] == lower[i];
    }
    return same;
}

bool po_header_check(struct work work, struct text path, const struct po_entry *entry)
{
    for (size_t start = 0; start <= entry->msgstr.length;) {
        size_t end = text_find(entry->msgstr, text_of("\n"), start);
        struct text line = text_slice(entry->msgstr, start, end);
        struct text charset = is_content_type(line) ? charset_of(line) : text_of("UTF-8");
        if (!is_utf8_name(charset)) {
            struct po_place place = {.path = path, .line = entry->line, .msgid = &entry->msgid};
            struct buffer why;
            po_message_start(&why, work.arena, "charset ");
            buffer_add_text(&why, charset);
            buffer_add_string(&why, " is not UTF-8");
            return po_fail(work, &place, &why);
        }
        start = end + 1;
    }
    return true;
}
