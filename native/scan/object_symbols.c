#include "object_symbols.h"

#include "hex_integer.h"
#include "json_read_number.h"
#include "process.h"
#include "pyrepr.h"
#include "pytext.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <stdlib.h>
#include <string.h>

enum { SYSV_CELLS = 7, CELL_NAME = 0, CELL_LETTER = 2, CELL_KIND = 3, CELL_SIZE = 4, CELL_SECTION = 6 };

struct section_class {
    const char *prefix;
    const char *name;
};

static const struct section_class section_classes[] = {
    {".tdata.rel.ro", "ro"}, {".tdata", "tls"}, {".tbss", "tls"},   {".data.rel.ro", "ro"}, {".rodata", "ro"},
    {".lrodata", "ro"},      {".data", "data"}, {".sdata", "data"}, {".ldata", "data"},     {".bss", "bss"},
    {".sbss", "bss"},        {".lbss", "bss"},  {"*COM*", "bss"},
};

static bool fail_object(struct work work, const struct object_file *object, const char *problem, struct text detail)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, object->program);
    buffer_add_string(&message, problem);
    buffer_add_string(&message, object->path);
    buffer_add_string(&message, ": ");
    buffer_add_text(&message, detail);
    return work_fail(work, "SystemExit", &message);
}

static struct text universal_newlines(struct arena *arena, struct text value)
{
    struct text pairs = text_replace_all(arena, value, text_of("\r\n"), text_of("\n"));
    return text_replace_all(arena, pairs, text_of("\r"), text_of("\n"));
}

static bool list_symbols(struct work work, const struct object_file *object, const char *options, struct list *lines)
{
    struct list command = {NULL, 0, 0};
    struct finished_process finished;
    struct list words = pytext_split_on(work.arena, text_of(options), ' ');
    list_add_text(work.arena, &command, text_of(object->symbol_lister));
    for (size_t i = 0; i < words.count; i++) {
        list_add_text(work.arena, &command, list_text(&words, i));
    }
    list_add_text(work.arena, &command, text_of(object->path));
    if (!process_run(work, &command, &finished) || !utf8_require_valid(work.arena, finished.output, work.failure) ||
        !utf8_require_valid(work.arena, finished.errors, work.failure)) {
        return false;
    }
    if (finished.return_code != 0) {
        return fail_object(work, object, ": nm failed on ", universal_newlines(work.arena, finished.errors));
    }
    *lines = pytext_splitlines(work.arena, universal_newlines(work.arena, finished.output));
    return true;
}

struct symbol_lists {
    struct list defined;
    struct list weak;
    struct list undefined;
    struct list mutable;
};

static bool is_letter_of(struct text kind, const char *letters)
{
    return kind.length == 1 && kind.bytes[0] != '\0' && strchr(letters, kind.bytes[0]) != NULL;
}

static void sort_symbol(struct arena *arena, struct symbol_lists *lists, struct text name, struct text kind)
{
    if (is_letter_of(kind, "Uwv")) {
        list_add_text(arena, &lists->undefined, name);
        return;
    }
    list_add_text(arena, &lists->defined, name);
    if (is_letter_of(kind, "WViIu")) {
        list_add_text(arena, &lists->weak, name);
    }
    if (is_letter_of(kind, "DBGSC")) {
        list_add_text(arena, &lists->mutable, name);
    }
}

static bool fail_unreadable(struct work work, const struct object_file *object, const char *what, struct text value)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, object->program);
    buffer_add_string(&message, ": unreadable nm ");
    buffer_add_string(&message, what);
    pyrepr_text(&message, value);
    buffer_add_string(&message, " in ");
    buffer_add_string(&message, object->path);
    return work_fail(work, "SystemExit", &message);
}

static struct text_set set_of(struct arena *arena, const struct list *texts)
{
    struct text_set set;
    text_set_build(arena, texts->items, texts->count, &set);
    return set;
}

static bool is_hex_word(struct text word)
{
    for (size_t i = 0; i < word.length; i++) {
        char lower = (char)(word.bytes[i] | 0x20);
        if (!((word.bytes[i] >= '0' && word.bytes[i] <= '9') || (lower >= 'a' && lower <= 'f'))) {
            return false;
        }
    }
    return word.length > 0;
}

static bool is_spaced_once(struct arena *arena, struct text line, const struct list *words)
{
    struct buffer joined;
    buffer_start(&joined, arena);
    for (size_t i = 0; i < words->count; i++) {
        buffer_add_string(&joined, i == 0 ? "" : " ");
        buffer_add_text(&joined, list_text(words, i));
    }
    return text_equal(buffer_text(&joined), line);
}

static bool is_posix_line(struct arena *arena, struct text line, const struct list *words)
{
    if (words->count < 2 || words->count > 4 || list_text(words, 1).length != 1 || !is_spaced_once(arena, line, words)) {
        return false;
    }
    for (size_t i = 2; i < words->count; i++) {
        if (!is_hex_word(list_text(words, i))) {
            return false;
        }
    }
    return true;
}

bool object_symbols_read(struct work work, const struct object_file *object, struct object_symbols *symbols)
{
    struct list lines;
    struct symbol_lists lists = {.defined = {NULL, 0, 0}};
    if (!list_symbols(work, object, "-g --format=posix", &lines)) {
        return false;
    }
    for (size_t i = 0; i < lines.count; i++) {
        struct list words = pytext_split_words(work.arena, list_text(&lines, i));
        if (!is_posix_line(work.arena, list_text(&lines, i), &words)) {
            return fail_unreadable(work, object, "line ", list_text(&lines, i));
        }
        sort_symbol(work.arena, &lists, list_text(&words, 0), list_text(&words, 1));
    }
    symbols->defined = set_of(work.arena, &lists.defined);
    symbols->weak = set_of(work.arena, &lists.weak);
    symbols->undefined = set_of(work.arena, &lists.undefined);
    symbols->mutable = set_of(work.arena, &lists.mutable);
    return true;
}

static bool read_cells(struct text line, struct text *cells)
{
    size_t start = 0;
    for (size_t i = 0; i < SYSV_CELLS; i++) {
        size_t end = text_find(line, text_of("|"), start);
        if ((end == line.length) != (i == SYSV_CELLS - 1)) {
            return false;
        }
        cells[i] = pytext_strip(text_slice(line, start, end));
        start = end + 1;
    }
    return true;
}

static bool is_read_only_after_relocation(struct text section)
{
    return text_starts_with(section, text_of(".data.rel.ro")) || text_starts_with(section, text_of(".tdata.rel.ro"));
}

struct sysv_reading {
    const struct object_file *object;
    struct list items;
    bool headed;
};

enum sysv_line { SYSV_OTHER, SYSV_SYMBOL, SYSV_REFUSED };

static bool has_blank(struct text name)
{
    size_t offset = 0;
    while (offset < name.length) {
        size_t length = 0;
        if (unicode_is_space(utf8_decode(name, offset, &length))) {
            return true;
        }
        offset += length;
    }
    return false;
}

static bool is_sysv_heading(struct arena *arena, struct text line)
{
    static const char *const columns[] = {"Name", "Value", "Class", "Type", "Size", "Line", "Section"};
    struct list words = pytext_split_words(arena, line);
    bool heading = words.count == sizeof columns / sizeof columns[0];
    for (size_t i = 0; heading && i < words.count; i++) {
        heading = text_is(list_text(&words, i), columns[i]);
    }
    return heading;
}

static enum sysv_line screen_line(struct work work, struct sysv_reading *reading, struct text line, struct text *cells)
{
    bool symbol = read_cells(line, cells);
    if (!symbol && reading->headed && line.length > 0) {
        fail_unreadable(work, reading->object, "line ", line);
        return SYSV_REFUSED;
    }
    reading->headed = reading->headed || is_sysv_heading(work.arena, line);
    if (symbol && has_blank(cells[CELL_NAME])) {
        fail_unreadable(work, reading->object, "symbol name ", cells[CELL_NAME]);
        return SYSV_REFUSED;
    }
    return symbol ? SYSV_SYMBOL : SYSV_OTHER;
}

bool object_mutable_read(struct work work, const struct object_file *object, struct object_symbols *symbols)
{
    struct list lines;
    struct sysv_reading reading = {object, {NULL, 0, 0}, false};
    if (!list_symbols(work, object, "-g --defined-only --format=sysv", &lines)) {
        return false;
    }
    for (size_t i = 0; i < lines.count; i++) {
        struct text cells[SYSV_CELLS];
        enum sysv_line kind = screen_line(work, &reading, list_text(&lines, i), cells);
        if (kind == SYSV_REFUSED) {
            return false;
        }
        if (kind == SYSV_SYMBOL && is_read_only_after_relocation(cells[CELL_SECTION])) {
            list_add_text(work.arena, &reading.items, cells[CELL_NAME]);
        }
    }
    struct text_set sealed_names = set_of(work.arena, &reading.items);
    symbols->mutable = text_set_minus(work.arena, &symbols->mutable, &sealed_names);
    return true;
}

struct data_object {
    struct text name;
    struct text size;
    const char *section;
    bool local;
};

static const char *class_of_section(struct text section, bool thread_local_object)
{
    if (thread_local_object) {
        return "tls";
    }
    for (size_t i = 0; i < sizeof section_classes / sizeof section_classes[0]; i++) {
        if (text_starts_with(section, text_of(section_classes[i].prefix))) {
            return section_classes[i].name;
        }
    }
    return NULL;
}

static int compare_data(const void *left, const void *right)
{
    const struct data_object *first = left;
    const struct data_object *second = right;
    int order = text_compare(first->name, second->name);
    order = order != 0 ? order : strcmp(first->section, second->section);
    order = order != 0 ? order : decimal_compare(first->size, second->size);
    return order != 0 ? order : (int)first->local - (int)second->local;
}

static bool read_size(struct work work, const struct object_file *object, struct text size, struct text *digits)
{
    enum hex_outcome outcome = hex_integer_digits(work.arena, size, digits);
    if (outcome == HEX_READ) {
        return true;
    }
    struct object_file scanner = {"cscan", object->symbol_lister, object->path};
    if (outcome == HEX_NOT_A_NUMBER) {
        return fail_unreadable(work, &scanner, "size ", size);
    }
    return work_fail_literal(work, "ValueError", "Exceeds the limit (4300 digits) for integer string conversion; "
                                                 "use sys.set_int_max_str_digits() to increase the limit");
}

static bool read_data_line(struct work work, struct sysv_reading *reading, struct text line)
{
    struct text cells[SYSV_CELLS];
    enum sysv_line kind = screen_line(work, reading, line, cells);
    if (kind != SYSV_SYMBOL) {
        return kind == SYSV_OTHER;
    }
    bool thread_local_object = text_is(cells[CELL_KIND], "TLS");
    const char *section = class_of_section(cells[CELL_SECTION], thread_local_object);
    if (section == NULL || (!thread_local_object && !text_is(cells[CELL_KIND], "OBJECT"))) {
        return true;
    }
    struct data_object data = {cells[CELL_NAME], {NULL, 0}, section, pytext_is_lowercase(cells[CELL_LETTER])};
    if (!read_size(work, reading->object, cells[CELL_SIZE], &data.size)) {
        return false;
    }
    struct data_object *item = list_add(work.arena, &reading->items, sizeof *item);
    *item = data;
    return true;
}

static struct json_value *data_json(struct arena *arena, const struct list *found)
{
    struct json_value *array = json_new(arena, JSON_ARRAY);
    const struct data_object *items = found->items;
    for (size_t i = 0; i < found->count; i++) {
        struct json_value *object = json_new(arena, JSON_OBJECT);
        json_put_literal(arena, object, "name", json_string(arena, items[i].name));
        json_put_literal(arena, object, "size", json_integer_from_digits(arena, items[i].size));
        json_put_literal(arena, object, "section", json_literal(arena, items[i].section));
        json_put_literal(arena, object, "local", json_boolean(arena, items[i].local));
        json_append(arena, array, object);
    }
    return array;
}

struct json_value *object_data_read(struct work work, const struct object_file *object)
{
    struct list lines;
    struct object_file scanner = {"cscan", object->symbol_lister, object->path};
    struct sysv_reading reading = {object, {NULL, 0, 0}, false};
    if (!list_symbols(work, &scanner, "--defined-only --format=sysv", &lines)) {
        return NULL;
    }
    for (size_t i = 0; i < lines.count; i++) {
        if (!read_data_line(work, &reading, list_text(&lines, i))) {
            return NULL;
        }
    }
    if (reading.items.count > 1) {
        qsort(reading.items.items, reading.items.count, sizeof(struct data_object), compare_data);
    }
    return data_json(work.arena, &reading.items);
}
