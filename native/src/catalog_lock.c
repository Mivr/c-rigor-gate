#include "catalog_lock.h"

#include "buffer.h"
#include "catalog_chain.h"

#include <string.h>

enum { WORD_LIMIT = 128 };

static const char lock_heading[] = "rigor-catalog-lock 1";

struct lines {
    struct text bytes;
    size_t start;
    size_t number;
};

struct reader {
    struct arena *arena;
    struct lines lines;
    struct catalog_lock *lock;
    struct text *problem;
};

bool catalog_is_word(struct text word)
{
    if (word.length == 0 || word.length > WORD_LIMIT) {
        return false;
    }
    for (size_t i = 0; i < word.length; i++) {
        if (word.bytes[i] <= ' ' || word.bytes[i] > '~') {
            return false;
        }
    }
    return true;
}

static bool next_line(struct lines *lines, struct text *line)
{
    if (lines->start >= lines->bytes.length) {
        return false;
    }
    const char *start = lines->bytes.bytes + lines->start;
    const char *end = memchr(start, '\n', lines->bytes.length - lines->start);
    if (end == NULL) {
        return false;
    }
    *line = (struct text){start, (size_t)(end - start)};
    lines->start += line->length + 1;
    lines->number++;
    return true;
}

static size_t split_words(struct text line, struct text *words, size_t limit)
{
    size_t count = 0;
    size_t start = 0;
    for (size_t i = 0; i <= line.length && count < limit; i++) {
        if (i == line.length || line.bytes[i] == ' ') {
            words[count++] = (struct text){line.bytes + start, i - start};
            start = i + 1;
        }
    }
    return start <= line.length ? limit + 1 : count;
}

static bool is_number(struct arena *arena, struct text word, size_t value)
{
    struct buffer spelled;
    buffer_start(&spelled, arena);
    buffer_add_unsigned(&spelled, value);
    return text_equal(word, buffer_text(&spelled));
}

static bool refuse(struct reader *reader, const char *why)
{
    struct buffer message;
    buffer_start(&message, reader->arena);
    buffer_add_string(&message, "not a lock: line ");
    buffer_add_unsigned(&message, reader->lines.number);
    buffer_add_string(&message, ": ");
    buffer_add_string(&message, why);
    *reader->problem = buffer_text(&message);
    return false;
}

static size_t count_entries(struct text bytes)
{
    size_t count = 0;
    for (size_t i = 0; i < bytes.length; i++) {
        count += bytes.bytes[i] == '\n' ? 1 : 0;
    }
    return count;
}

static bool read_top(struct reader *reader)
{
    struct text line = {NULL, 0};
    struct text words[2];
    if (!next_line(&reader->lines, &line) || !text_is(line, lock_heading)) {
        return refuse(reader, "the first line is not the heading");
    }
    bool scope = next_line(&reader->lines, &line) && split_words(line, words, 2) == 2 && text_is(words[0], "scope");
    if (!scope || !catalog_is_word(words[1])) {
        return refuse(reader, "not a scope line");
    }
    reader->lock->scope = words[1];
    return true;
}

static bool read_entry(struct reader *reader, struct text line)
{
    struct text words[4];
    struct catalog_lock *lock = reader->lock;
    bool shaped = split_words(line, words, 4) == 4 && text_is(words[0], "entry") && is_number(reader->arena, words[1], lock->count);
    if (!shaped || !catalog_is_word(words[2]) || !catalog_is_digest(words[3])) {
        return refuse(reader, "not the next entry line");
    }
    lock->entries[lock->count++] = (struct catalog_lock_entry){words[2], words[3]};
    return true;
}

static bool read_head(struct reader *reader, struct text line)
{
    struct text words[3];
    struct catalog_lock *lock = reader->lock;
    if (split_words(line, words, 3) != 3 || !is_number(reader->arena, words[1], lock->count) || !catalog_is_digest(words[2])) {
        return refuse(reader, "not the head line");
    }
    if (reader->lines.start != reader->lines.bytes.length) {
        return refuse(reader, "the head line is not the last line");
    }
    lock->head = words[2];
    if (!text_equal(lock->head, catalog_lock_chain(reader->arena, lock, lock->count))) {
        return refuse(reader, "the head is not the chain of the entries");
    }
    return true;
}

static bool read_body(struct reader *reader)
{
    struct text line = {NULL, 0};
    while (next_line(&reader->lines, &line)) {
        if (text_starts_with(line, text_of("head "))) {
            return read_head(reader, line);
        }
        if (!read_entry(reader, line)) {
            return false;
        }
    }
    return refuse(reader, "no head line, or no line end after it");
}

bool catalog_lock_parse(struct arena *arena, struct text bytes, struct catalog_lock *lock, struct text *problem)
{
    struct reader reader = {arena, {bytes, 0, 0}, lock, problem};
    *lock = (struct catalog_lock){{NULL, 0}, NULL, 0, {NULL, 0}};
    lock->entries = arena_allocate(arena, (count_entries(bytes) + 1) * sizeof *lock->entries);
    return read_top(&reader) && read_body(&reader);
}

struct text catalog_lock_chain(struct arena *arena, const struct catalog_lock *lock, size_t length)
{
    struct text link = catalog_chain_start(arena, lock->scope);
    for (size_t i = 0; i < length && i < lock->count && link.bytes != NULL; i++) {
        link = catalog_chain_next(arena, link, lock->entries[i].hash);
    }
    return link.bytes == NULL ? (struct text){"", 0} : link;
}

struct text catalog_lock_text(struct arena *arena, const struct catalog_lock *lock)
{
    struct buffer text;
    buffer_start(&text, arena);
    buffer_add_string(&text, lock_heading);
    buffer_add_string(&text, "\nscope ");
    buffer_add_text(&text, lock->scope);
    for (size_t i = 0; i < lock->count; i++) {
        buffer_add_string(&text, "\nentry ");
        buffer_add_unsigned(&text, i);
        buffer_add_byte(&text, ' ');
        buffer_add_text(&text, lock->entries[i].name);
        buffer_add_byte(&text, ' ');
        buffer_add_text(&text, lock->entries[i].hash);
    }
    buffer_add_string(&text, "\nhead ");
    buffer_add_unsigned(&text, lock->count);
    buffer_add_byte(&text, ' ');
    buffer_add_text(&text, lock->head);
    buffer_add_byte(&text, '\n');
    return buffer_text(&text);
}
