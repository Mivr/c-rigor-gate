#include "directives.h"

#include "lexer.h"
#include "pytext.h"
#include "tokens.h"
#include "unicode_normal.h"
#include "utf8.h"

static const char line_marker_reason[] = "a GNU line marker: only the compiler writes one";
static const char unicode_directive_reason[] =
    "a directive after Unicode white space or a universal character name: the compile honours it, clang -E does not";
static const char include_variant_reason[] =
    "an #import or #include_next: the decoupling scan reads only #include, so the edge it makes would not be judged";
static const char parent_segment_reason[] =
    "a .. path segment in a directive: the file it names depends on the directories around the product";

static char byte_at(struct text value, size_t offset)
{
    return offset < value.length ? value.bytes[offset] : '\0';
}

static bool is_digit(char letter)
{
    return letter >= '0' && letter <= '9';
}

static bool is_hex_digit(char letter)
{
    char lower = (char)(letter | 0x20);
    return is_digit(letter) || (lower >= 'a' && lower <= 'f');
}

static size_t braced_name_length(struct text line, size_t offset)
{
    size_t end = offset + 3;
    while (end < line.length && line.bytes[end] != '}' && line.bytes[end] != '\n') {
        end++;
    }
    return end < line.length && line.bytes[end] == '}' ? end + 1 - offset : 0;
}

static size_t hex_name_length(struct text line, size_t offset, size_t digits)
{
    for (size_t i = 0; i < digits; i++) {
        if (!is_hex_digit(byte_at(line, offset + 2 + i))) {
            return 0;
        }
    }
    return digits + 2;
}

static size_t universal_name_length(struct text line, size_t offset)
{
    char letter = byte_at(line, offset) == '\\' ? byte_at(line, offset + 1) : '\0';
    if ((letter == 'u' || letter == 'N') && byte_at(line, offset + 2) == '{') {
        return braced_name_length(line, offset);
    }
    return letter == 'u' ? hex_name_length(line, offset, 4) : letter == 'U' ? hex_name_length(line, offset, 8) : 0;
}

static size_t blank_length(struct text line, size_t offset)
{
    size_t length = 0;
    if (offset < line.length && is_directive_blank(utf8_decode(line, offset, &length))) {
        return length;
    }
    return universal_name_length(line, offset);
}

size_t directive_blanks(struct text line, size_t offset)
{
    size_t end = offset;
    size_t length = blank_length(line, end);
    while (length > 0) {
        end += length;
        length = blank_length(line, end);
    }
    return end - offset;
}

static size_t hash_length(struct text line, size_t offset)
{
    if (byte_at(line, offset) == '#') {
        return 1;
    }
    return byte_at(line, offset) == '%' && byte_at(line, offset + 1) == ':' ? 2 : 0;
}

bool directive_body(struct text line, struct text *body)
{
    size_t start = directive_blanks(line, 0);
    size_t hash = hash_length(line, start);
    if (hash == 0) {
        return false;
    }
    start += hash;
    *body = text_from(line, start + directive_blanks(line, start));
    return true;
}

bool directive_word(struct text body, const char *word, struct text *rest)
{
    if (!text_starts_with(body, text_of(word))) {
        return false;
    }
    *rest = text_from(body, text_of(word).length);
    size_t length = 0;
    unsigned long following = rest->length == 0 ? ' ' : utf8_decode(*rest, 0, &length);
    return following != '_' && !unicode_is_alnum(following);
}

bool directive_definition(struct text line, struct definition *definition)
{
    struct text body;
    if (!directive_body(line, &body)) {
        return false;
    }
    definition->undefines = directive_word(body, "undef", &definition->rest);
    if (!definition->undefines && !directive_word(body, "define", &definition->rest)) {
        return false;
    }
    size_t start = directive_blanks(definition->rest, 0);
    size_t length = identifier_length(definition->rest, start);
    definition->name = text_slice(definition->rest, start, start + length);
    definition->rest = text_from(definition->rest, start + length);
    return true;
}

bool directive_pragma(struct text line, struct text *rest)
{
    struct text body;
    return directive_body(line, &body) && directive_word(body, "pragma", rest);
}

static size_t quoted_end(struct text line, size_t start)
{
    size_t end = start;
    while (end < line.length && line.bytes[end] != '"') {
        size_t length = 1;
        if (line.bytes[end] == '\\') {
            if (end + 1 >= line.length) {
                return line.length;
            }
            utf8_decode(line, end + 1, &length);
            length++;
        }
        end += length;
    }
    return end;
}

static bool is_flag_list(struct text flags)
{
    for (size_t i = 0; i < flags.length; i++) {
        bool starts_flag = flags.bytes[i] == ' ' && is_digit(byte_at(flags, i + 1));
        if (!starts_flag && (!is_digit(flags.bytes[i]) || i == 0)) {
            return false;
        }
    }
    return true;
}

bool directive_marker(struct text line, struct line_marker *marker)
{
    size_t end = 2;
    if (!text_starts_with(line, text_of("# "))) {
        return false;
    }
    while (is_digit(byte_at(line, end))) {
        end++;
    }
    if (end == 2 || byte_at(line, end) != ' ' || byte_at(line, end + 1) != '"') {
        return false;
    }
    marker->digits = text_slice(line, 2, end);
    size_t quote = quoted_end(line, end + 2);
    if (quote >= line.length) {
        return false;
    }
    marker->file = text_slice(line, end + 2, quote);
    marker->flags = text_from(line, quote + 1);
    return is_flag_list(marker->flags);
}

struct text directive_normal(struct arena *arena, struct text body)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    size_t offset = 0;
    while (offset < body.length) {
        size_t blanks = directive_blanks(body, offset);
        if (blanks > 0) {
            buffer_add_byte(&out, ' ');
            offset += blanks;
            continue;
        }
        size_t length = 0;
        utf8_decode(body, offset, &length);
        buffer_add(&out, body.bytes + offset, length);
        offset += length;
    }
    return pytext_strip(buffer_text(&out));
}

static bool only_plain_blanks(struct text line, size_t start, size_t length)
{
    for (size_t i = start; i < start + length; i++) {
        bool plain = line.bytes[i] == ' ' || line.bytes[i] == '\t' || line.bytes[i] == '\f' || line.bytes[i] == '\v';
        if (!plain) {
            return false;
        }
    }
    return true;
}

static bool has_foreign_blank(struct text line)
{
    size_t before = directive_blanks(line, 0);
    size_t hash = hash_length(line, before);
    if (hash == 0) {
        return false;
    }
    size_t inside = before + hash;
    size_t middle = directive_blanks(line, inside);
    size_t after = inside + middle + word_bytes(line, inside + middle);
    return !only_plain_blanks(line, 0, before) || !only_plain_blanks(line, inside, middle) ||
           !only_plain_blanks(line, after, directive_blanks(line, after));
}

static void refuse(struct arena *arena, struct list *refusals, struct refusal refusal)
{
    struct refusal *item = list_add(arena, refusals, sizeof *item);
    *item = refusal;
}

static bool is_include_variant(struct text body)
{
    struct text rest;
    return directive_word(body, "import", &rest) || directive_word(body, "include_next", &rest);
}

static bool is_path_byte(char letter)
{
    bool lower = letter >= 'a' && letter <= 'z';
    bool upper = letter >= 'A' && letter <= 'Z';
    return lower || upper || is_digit(letter) || letter == '_' || letter == '-' || letter == '.';
}

static bool is_parent_at(struct text body, size_t place)
{
    char before = place > 0 ? body.bytes[place - 1] : ' ';
    char after = byte_at(body, place + 2);
    bool alone = !is_path_byte(before) && !is_path_byte(after);
    return alone && (before == '/' || after == '/');
}

static bool has_parent_segment(struct text body)
{
    for (size_t i = 0; i + 1 < body.length; i++) {
        if (body.bytes[i] == '.' && body.bytes[i + 1] == '.' && is_parent_at(body, i)) {
            return true;
        }
    }
    return false;
}

static void include_refusals(struct arena *arena, const struct logical_line *item, struct text body, struct list *refusals)
{
    if (is_include_variant(body)) {
        refuse(arena, refusals, (struct refusal){item->line, "include-variant", include_variant_reason});
    }
    if (has_parent_segment(body)) {
        refuse(arena, refusals, (struct refusal){item->line, "parent-segment", parent_segment_reason});
    }
}

void directive_refusals(struct arena *arena, const struct list *lines, struct list *refusals)
{
    const struct logical_line *items = lines->items;
    for (size_t i = 0; i < lines->count; i++) {
        struct text body;
        bool directive = directive_body(items[i].text, &body);
        if (directive && is_digit(byte_at(body, 0))) {
            refuse(arena, refusals, (struct refusal){items[i].line, "line-marker", line_marker_reason});
        }
        if (has_foreign_blank(items[i].text)) {
            struct refusal foreign = {items[i].line, "unicode-directive", unicode_directive_reason};
            refuse(arena, refusals, foreign);
        }
        if (directive) {
            include_refusals(arena, &items[i], body, refusals);
        }
    }
}

bool source_refusals(struct work work, struct text source, struct list *refusals)
{
    struct list lines = {NULL, 0, 0};
    if (!logical_lines(work, source, &lines)) {
        return false;
    }
    directive_refusals(work.arena, &lines, refusals);
    return true;
}
