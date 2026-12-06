#include "catalog_lock.h"

#include "buffer.h"
#include "catalog_chain.h"

#include <string.h>

enum { LINE_LIMIT = 159, NAME_LIMIT = 47, WORD_LIMIT = 5, SCOPE_LIMIT = 65535, DECIMAL_BASE = 10 };

static const char int64_magnitude[] = "9223372036854775807";
static const char int64_low_magnitude[] = "9223372036854775808";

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

static bool is_word_start(char letter)
{
    return letter >= 'a' && letter <= 'z';
}

static bool is_name_byte(char letter)
{
    return letter == '.' || is_word_start(letter) || (letter >= '0' && letter <= '9') || letter == '_';
}

bool catalog_is_name(struct text name)
{
    bool good = name.length > 0 && name.length <= NAME_LIMIT && name.bytes[name.length - 1] != '.';
    for (size_t i = 0; good && i < name.length; i++) {
        char letter = name.bytes[i];
        bool starts = i == 0 || name.bytes[i - 1] == '.';
        good = starts ? is_word_start(letter) : is_name_byte(letter);
    }
    return good;
}

static bool is_decimal(struct text word)
{
    bool good = word.length > 0 && (word.length == 1 || word.bytes[0] != '0');
    for (size_t i = 0; good && i < word.length; i++) {
        good = word.bytes[i] >= '0' && word.bytes[i] <= '9';
    }
    return good;
}

static bool at_most(struct text digits, const char *limit)
{
    size_t length = strlen(limit);
    return digits.length < length || (digits.length == length && memcmp(digits.bytes, limit, length) <= 0);
}

bool catalog_is_signed(struct text word)
{
    bool negative = word.length > 0 && word.bytes[0] == '-';
    struct text digits = negative ? (struct text){word.bytes + 1, word.length - 1} : word;
    bool formed = is_decimal(digits) && !(negative && text_is(digits, "0"));
    return formed && at_most(digits, negative ? int64_low_magnitude : int64_magnitude);
}

static int magnitude_compare(struct text first, struct text second)
{
    if (first.length != second.length) {
        return first.length < second.length ? -1 : 1;
    }
    int order = memcmp(first.bytes, second.bytes, first.length);
    return order < 0 ? -1 : order > 0 ? 1 : 0;
}

int catalog_signed_compare(struct text left, struct text right)
{
    bool left_below = left.length > 0 && left.bytes[0] == '-';
    bool right_below = right.length > 0 && right.bytes[0] == '-';
    if (left_below != right_below) {
        return left_below ? -1 : 1;
    }
    struct text first = left_below ? (struct text){left.bytes + 1, left.length - 1} : left;
    struct text second = right_below ? (struct text){right.bytes + 1, right.length - 1} : right;
    int order = magnitude_compare(first, second);
    return left_below ? -order : order;
}

static bool is_number(struct text word, size_t value)
{
    size_t read = 0;
    for (size_t i = 0; is_decimal(word) && i < word.length && read <= value; i++) {
        read = read * DECIMAL_BASE + (size_t)(word.bytes[i] - '0');
    }
    return is_decimal(word) && word.length <= DECIMAL_BASE && read == value;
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
    return line->length <= LINE_LIMIT;
}

static size_t split_words(struct text line, struct text *words)
{
    size_t count = 0;
    size_t start = 0;
    for (size_t i = 0; i <= line.length; i++) {
        if (i < line.length && line.bytes[i] != ' ') {
            continue;
        }
        if (count == WORD_LIMIT || i == start) {
            return WORD_LIMIT + 1;
        }
        words[count++] = (struct text){line.bytes + start, i - start};
        start = i + 1;
    }
    return count;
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

static size_t count_lines(struct text bytes)
{
    size_t count = 0;
    for (size_t i = 0; i < bytes.length; i++) {
        count += bytes.bytes[i] == '\n' ? 1 : 0;
    }
    return count;
}

static bool is_scope(struct text word)
{
    size_t value = 0;
    for (size_t i = 0; is_decimal(word) && word.length <= DECIMAL_BASE / 2 && i < word.length; i++) {
        value = value * DECIMAL_BASE + (size_t)(word.bytes[i] - '0');
    }
    return text_is(word, "library") || (is_decimal(word) && word.length <= DECIMAL_BASE / 2 && value <= SCOPE_LIMIT);
}

static bool read_first(struct reader *reader)
{
    struct text line = {NULL, 0};
    struct text words[WORD_LIMIT];
    bool read = next_line(&reader->lines, &line) && split_words(line, words) == 4;
    if (!read || !text_is(words[0], "lock") || !text_is(words[1], "1") || !catalog_is_name(words[2]) || !is_scope(words[3])) {
        return refuse(reader, "the first line is not 'lock 1 NAME SCOPE'");
    }
    reader->lock->name = words[2];
    reader->lock->scope = words[3];
    return true;
}

static bool add_range(struct reader *reader, const struct text *words)
{
    struct catalog_lock_entry *entry = &reader->lock->entries[reader->lock->count - 1];
    bool record = text_is(words[1], "record");
    for (size_t i = 0; i < entry->range_count; i++) {
        bool same = entry->ranges[i].record == record && text_equal(entry->ranges[i].field, words[2]);
        if (same || (entry->ranges[i].record && !record)) {
            return refuse(reader, "a range line repeated, or a field range after a record range");
        }
    }
    entry->ranges[entry->range_count++] = (struct catalog_lock_range){record, words[2], words[3], words[4]};
    return true;
}

static bool read_range(struct reader *reader, const struct text *words, size_t count)
{
    bool part = count == 5 && (text_is(words[1], "field") || text_is(words[1], "record"));
    if (!part || !catalog_is_name(words[2]) || !catalog_is_signed(words[3]) || !catalog_is_signed(words[4])) {
        return refuse(reader, "not a range line");
    }
    if (reader->lock->count == 0) {
        return refuse(reader, "a range line before the first entry");
    }
    return add_range(reader, words);
}

static bool read_entry(struct reader *reader, const struct text *words, size_t count)
{
    struct catalog_lock *lock = reader->lock;
    bool shaped = count == 3 && is_number(words[0], lock->count) && catalog_is_name(words[1]) && catalog_is_digest(words[2]);
    if (!shaped) {
        return refuse(reader, "not the next entry line");
    }
    struct catalog_lock_entry *entry = &lock->entries[lock->count++];
    *entry = (struct catalog_lock_entry){words[1], words[2], NULL, 0};
    entry->ranges = arena_allocate(reader->arena, (count_lines(reader->lines.bytes) + 1) * sizeof *entry->ranges);
    return true;
}

static bool read_head(struct reader *reader, const struct text *words, size_t count)
{
    struct catalog_lock *lock = reader->lock;
    if (count != 3 || !is_number(words[1], lock->count) || !catalog_is_digest(words[2])) {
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
    struct text words[WORD_LIMIT];
    while (next_line(&reader->lines, &line)) {
        size_t count = split_words(line, words);
        bool read = count > WORD_LIMIT ? refuse(reader, "not a line of a lock")
                    : text_is(words[0], "head") ? read_head(reader, words, count)
                    : text_is(words[0], "range") ? read_range(reader, words, count)
                    : read_entry(reader, words, count);
        if (!read || text_is(words[0], "head")) {
            return read;
        }
    }
    return refuse(reader, "no head line, a line too long, or no line end");
}

bool catalog_lock_parse(struct arena *arena, struct text bytes, struct catalog_lock *lock, struct text *problem)
{
    struct reader reader = {arena, {bytes, 0, 0}, lock, problem};
    *lock = (struct catalog_lock){{NULL, 0}, {NULL, 0}, NULL, 0, {NULL, 0}};
    lock->entries = arena_allocate(arena, (count_lines(bytes) + 1) * sizeof *lock->entries);
    return read_first(&reader) && read_body(&reader);
}

struct text catalog_lock_chain(struct arena *arena, const struct catalog_lock *lock, size_t length)
{
    struct text link = catalog_chain_start(arena, lock->name);
    for (size_t i = 0; i < length && i < lock->count && link.bytes != NULL; i++) {
        link = catalog_chain_next(arena, link, lock->entries[i].hash);
    }
    return link.bytes == NULL ? (struct text){"", 0} : link;
}

static void add_entry_lines(struct buffer *text, const struct catalog_lock_entry *entry, size_t index)
{
    buffer_add_unsigned(text, index);
    buffer_add_byte(text, ' ');
    buffer_add_text(text, entry->name);
    buffer_add_byte(text, ' ');
    buffer_add_text(text, entry->hash);
    buffer_add_byte(text, '\n');
    for (size_t i = 0; i < entry->range_count; i++) {
        buffer_add_string(text, entry->ranges[i].record ? "range record " : "range field ");
        buffer_add_text(text, entry->ranges[i].field);
        buffer_add_byte(text, ' ');
        buffer_add_text(text, entry->ranges[i].low);
        buffer_add_byte(text, ' ');
        buffer_add_text(text, entry->ranges[i].high);
        buffer_add_byte(text, '\n');
    }
}

struct text catalog_lock_text(struct arena *arena, const struct catalog_lock *lock)
{
    struct buffer text;
    buffer_start(&text, arena);
    buffer_add_string(&text, "lock 1 ");
    buffer_add_text(&text, lock->name);
    buffer_add_byte(&text, ' ');
    buffer_add_text(&text, lock->scope);
    buffer_add_byte(&text, '\n');
    for (size_t i = 0; i < lock->count; i++) {
        add_entry_lines(&text, &lock->entries[i], i);
    }
    buffer_add_string(&text, "head ");
    buffer_add_unsigned(&text, lock->count);
    buffer_add_byte(&text, ' ');
    buffer_add_text(&text, lock->head);
    buffer_add_byte(&text, '\n');
    return buffer_text(&text);
}
