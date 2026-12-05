#include "po_read.h"

#include "po_error.h"
#include "po_unquote.h"
#include "pytext.h"
#include "utf8.h"

enum { SHOWN_CHARACTERS = 40 };

struct draft {
    struct buffer msgid;
    struct buffer msgstr;
    bool has_msgstr;
    size_t line;
};

struct po_reader {
    struct work work;
    const struct po_file *file;
    struct list drafts;
    size_t line;
    struct po_place place;
};

static const struct po_place *place_of(struct po_reader *reader, const struct text *msgid)
{
    reader->place = (struct po_place){.path = reader->file->name, .line = reader->line, .msgid = msgid};
    return &reader->place;
}

static struct draft *last_draft(const struct po_reader *reader)
{
    struct draft *drafts = reader->drafts.items;
    return reader->drafts.count == 0 ? NULL : &drafts[reader->drafts.count - 1];
}

static bool check_utf8(struct po_reader *reader)
{
    struct utf8_problem problem;
    if (!utf8_find_problem(reader->file->data, &problem)) {
        return true;
    }
    struct po_place place = {.path = reader->file->name, .line = 1};
    for (size_t i = 0; i < problem.start; i++) {
        place.line += reader->file->data.bytes[i] == '\n' ? 1 : 0;
    }
    return po_fail_literal(reader->work, &place, "invalid UTF-8");
}

static bool is_blank(char byte)
{
    return byte == ' ' || byte == '\t' || byte == '\r';
}

static struct text strip_blanks(struct text value)
{
    size_t start = 0;
    size_t end = value.length;
    while (start < end && is_blank(value.bytes[start])) {
        start++;
    }
    while (end > start && is_blank(value.bytes[end - 1])) {
        end--;
    }
    return text_slice(value, start, end);
}

static bool next_line(struct text *rest, struct text *line)
{
    if (rest->bytes == NULL) {
        return false;
    }
    size_t length = text_find(*rest, text_of("\n"), 0);
    *line = strip_blanks(text_slice(*rest, 0, length));
    *rest = length == rest->length ? (struct text){NULL, 0} : text_from(*rest, length + 1);
    return true;
}

static bool is_fuzzy(struct text flags)
{
    for (size_t start = 0; start <= flags.length;) {
        size_t end = text_find(flags, text_of(","), start);
        if (text_is(pytext_strip(text_slice(flags, start, end)), "fuzzy")) {
            return true;
        }
        start = end + 1;
    }
    return false;
}

static bool read_comment(struct po_reader *reader, struct text line)
{
    bool fuzzy = text_starts_with(line, text_of("#,")) && is_fuzzy(text_from(line, 2));
    return !fuzzy || po_fail_literal(reader->work, place_of(reader, NULL), "fuzzy entries are not supported");
}

static bool is_unsupported(struct text line)
{
    return text_starts_with(line, text_of("msgctxt")) || text_starts_with(line, text_of("msgid_plural")) || text_starts_with(line, text_of("msgstr["));
}

static bool refuse_unsupported(struct po_reader *reader, struct text line)
{
    struct text word = text_slice(line, 0, text_find(line, text_of(" "), 0));
    word = text_slice(word, 0, text_find(word, text_of("["), 0));
    return po_fail_about(reader->work, place_of(reader, NULL), word, " is not supported");
}

static bool read_continuation(struct po_reader *reader, struct text line)
{
    struct draft *draft = last_draft(reader);
    if (draft == NULL) {
        return po_fail_literal(reader->work, place_of(reader, NULL), "a continuation line outside an entry");
    }
    struct text msgid = buffer_text(&draft->msgid);
    return po_unquote(reader->work, place_of(reader, &msgid), line, draft->has_msgstr ? &draft->msgstr : &draft->msgid);
}

static bool check_finished(struct po_reader *reader)
{
    const struct draft *draft = last_draft(reader);
    if (draft == NULL || draft->has_msgstr) {
        return true;
    }
    struct text msgid = buffer_text(&draft->msgid);
    struct po_place place = {.path = reader->file->name, .line = draft->line, .msgid = &msgid};
    return po_fail_literal(reader->work, &place, "msgid without a msgstr");
}

static bool read_msgid(struct po_reader *reader, struct text token)
{
    if (!check_finished(reader)) {
        return false;
    }
    struct draft *draft = list_add(reader->work.arena, &reader->drafts, sizeof *draft);
    buffer_start(&draft->msgid, reader->work.arena);
    buffer_start(&draft->msgstr, reader->work.arena);
    draft->line = reader->line;
    return po_unquote(reader->work, place_of(reader, NULL), token, &draft->msgid);
}

static bool read_msgstr(struct po_reader *reader, struct text token)
{
    struct draft *draft = last_draft(reader);
    struct text msgid = draft == NULL ? text_of("") : buffer_text(&draft->msgid);
    if (draft == NULL || draft->has_msgstr) {
        return po_fail_literal(reader->work, place_of(reader, draft == NULL ? NULL : &msgid), "msgstr without a msgid");
    }
    draft->has_msgstr = true;
    return po_unquote(reader->work, place_of(reader, &msgid), token, &draft->msgstr);
}

static bool refuse_syntax(struct po_reader *reader, struct text line)
{
    size_t end = 0;
    for (size_t shown = 0; shown < SHOWN_CHARACTERS && end < line.length; shown++) {
        size_t length = 1;
        utf8_decode(line, end, &length);
        end += length;
    }
    const struct draft *draft = last_draft(reader);
    struct text msgid = draft == NULL ? text_of("") : buffer_text(&draft->msgid);
    const struct po_place *place = place_of(reader, draft == NULL ? NULL : &msgid);
    return po_fail_showing(reader->work, place, "syntax error: ", text_slice(line, 0, end));
}

static bool read_keyword(struct po_reader *reader, struct text line)
{
    size_t length = text_find(line, text_of(" "), 0);
    struct text word = text_slice(line, 0, length);
    struct text token = length == line.length ? text_of("") : pytext_strip(text_from(line, length + 1));
    if (text_is(word, "msgid")) {
        return read_msgid(reader, token);
    }
    return text_is(word, "msgstr") ? read_msgstr(reader, token) : refuse_syntax(reader, line);
}

static bool read_line(struct po_reader *reader, struct text line)
{
    if (line.length == 0) {
        return true;
    }
    if (line.bytes[0] == '#') {
        return read_comment(reader, line);
    }
    if (is_unsupported(line)) {
        return refuse_unsupported(reader, line);
    }
    return line.bytes[0] == '"' ? read_continuation(reader, line) : read_keyword(reader, line);
}

static bool keep_entries(struct po_reader *reader, struct po_entries *entries)
{
    const struct draft *drafts = reader->drafts.items;
    po_entries_start(reader->work.arena, entries, reader->drafts.count);
    for (size_t i = 0; i < reader->drafts.count; i++) {
        struct po_entry entry = {buffer_text(&drafts[i].msgid), buffer_text(&drafts[i].msgstr), drafts[i].line};
        if (!po_entries_add(reader->work, reader->file->name, entries, &entry)) {
            return false;
        }
    }
    return true;
}

bool po_read(struct work work, const struct po_file *file, struct po_entries *entries)
{
    struct po_reader reader = {.work = work, .file = file};
    if (!check_utf8(&reader)) {
        return false;
    }
    struct text rest = file->data;
    struct text line;
    while (next_line(&rest, &line)) {
        reader.line++;
        if (!read_line(&reader, line)) {
            return false;
        }
    }
    return check_finished(&reader) && keep_entries(&reader, entries);
}
