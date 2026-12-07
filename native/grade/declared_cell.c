#include "declared_cell.h"

#include "git_objects.h"
#include "pytext.h"
#include "tree_config.h"

#include <string.h>

enum { CONFIG_LIMIT = 65536, LINE_LIMIT = 1024 };

static const char default_cell[] = "product";
static const char config_path[] = ".buckconfig";
static const char config_directory[] = ".buckconfig.d";
static const char config_local[] = ".buckconfig.local";

struct cell_read {
    struct text section;
    struct text name;
    const char *refusal;
};

static bool is_printable(struct text line)
{
    for (size_t i = 0; i < line.length; i++) {
        unsigned char byte = (unsigned char)line.bytes[i];
        if ((byte < ' ' && byte != '\t') || byte > '~') {
            return false;
        }
    }
    return true;
}

static bool is_root_path(struct text value)
{
    return text_is(value, ".") || text_is(value, "./");
}

static bool is_plain_path(struct text value)
{
    static const char allowed[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.+-/";
    bool good = value.length > 0 && value.bytes[value.length - 1] != '/';
    for (size_t i = 0; good && i < value.length; i++) {
        bool starts = i == 0 || value.bytes[i - 1] == '/';
        bool known = memchr(allowed, value.bytes[i], sizeof allowed - 1) != NULL;
        good = known && !(starts && (value.bytes[i] == '.' || value.bytes[i] == '/'));
    }
    return good;
}

static bool is_cells_section(struct text section)
{
    return text_is(section, "[cells]") || text_is(section, "[repositories]");
}

static void read_pair(struct cell_read *read, struct text line, size_t equals)
{
    struct text key = pytext_strip(text_slice(line, 0, equals));
    struct text value = pytext_strip(text_from(line, equals + 1));
    if (!is_cells_section(read->section)) {
        return;
    }
    if (!is_root_path(value)) {
        read->refusal = is_plain_path(value) ? read->refusal : "a cell path that is not . or a plain relative path";
        return;
    }
    if (read->name.length > 0) {
        read->refusal = "two cells at the product's root";
        return;
    }
    read->name = key;
}

static void read_line(struct cell_read *read, struct text raw)
{
    struct text line = pytext_strip(raw);
    size_t equals = text_find(line, text_of("="), 0);
    if (raw.length > LINE_LIMIT || !is_printable(raw)) {
        read->refusal = "a line that is too long or holds a byte other than printable ASCII";
    } else if (line.length == 0 || line.bytes[0] == '#' || line.bytes[0] == ';') {
        return;
    } else if (line.bytes[0] == '[') {
        read->section = line;
        read->refusal = line.bytes[line.length - 1] == ']' ? read->refusal : "a section header without ]";
    } else if (equals == 0 || equals >= line.length) {
        read->refusal = "a line that is neither a [section] nor KEY = VALUE";
    } else {
        read_pair(read, line, equals);
    }
}

static struct cell_read read_config(struct arena *arena, struct text bytes)
{
    struct cell_read read = {text_of(""), text_of(""), NULL};
    if (bytes.length > CONFIG_LIMIT) {
        read.refusal = "larger than 64 KiB";
        return read;
    }
    struct list lines = pytext_split_on(arena, bytes, '\n');
    for (size_t i = 0; i < lines.count && read.refusal == NULL; i++) {
        read_line(&read, list_text(&lines, i));
    }
    return read;
}

static const struct git_entry *find_config(const struct git_entries *entries)
{
    for (size_t i = 0; i < entries->count; i++) {
        if (text_is(entries->items[i].path, config_path)) {
            return &entries->items[i];
        }
    }
    return NULL;
}

static bool has_more_config(const struct git_entries *entries)
{
    bool found = false;
    for (size_t i = 0; i < entries->count; i++) {
        struct text path = entries->items[i].path;
        bool inside = text_starts_with(path, text_of(config_directory)) && path.length > sizeof config_directory - 1 &&
                      path.bytes[sizeof config_directory - 1] == '/';
        found = found || inside || text_is(path, config_directory) || text_is(path, config_local);
    }
    return found;
}

static void refuse_name(struct grading *grading, struct text name, const char *refusal)
{
    grading->cell_declared = name;
    grading->cell_refusal = text_of(refusal);
}

static void take_config(struct grading *grading, struct text bytes)
{
    struct cell_read read = read_config(grading->arena, bytes);
    if (read.refusal != NULL) {
        refuse_name(grading, text_of(""), read.refusal);
    } else if (read.name.length == 0) {
        return;
    } else if (!tree_config_is_cell_name(read.name)) {
        refuse_name(grading, read.name, "not a product cell name: [a-z][a-z0-9_]* in at most 32 bytes, and no cell or alias of the grade");
    } else {
        grading->options.cell = read.name;
    }
}

static bool take_entry(struct grading *grading, const struct git *git, const struct git_entry *config)
{
    struct text bytes;
    if (!text_is(config->mode, "100644") && !text_is(config->mode, "100755")) {
        refuse_name(grading, text_of(""), "not a plain file");
        return true;
    }
    if (!git_read_blobs(git, &config->blob, 1, &bytes)) {
        return false;
    }
    take_config(grading, bytes);
    return true;
}

bool declared_cell_choose(struct grading *grading, const struct git *git)
{
    struct git_entries entries;
    if (grading->options.cell_given) {
        return true;
    }
    grading->options.cell = text_of(default_cell);
    if (!git_list_tree(git, grading->head, &entries)) {
        return false;
    }
    if (has_more_config(&entries)) {
        refuse_name(grading, text_of(""), "a .buckconfig.d or .buckconfig.local, which Buck2 reads too");
        return true;
    }
    const struct git_entry *config = find_config(&entries);
    return config == NULL || take_entry(grading, git, config);
}

void declared_cell_note(const struct grading *grading, struct arena *arena, struct gate_result *notes)
{
    if (grading->cell_refusal.length == 0) {
        return;
    }
    struct json_value *finding = result_add_finding(arena, notes, "product-cell-refused", SEVERITY_ERROR);
    json_put_text(arena, finding, "path", text_of(config_path));
    json_put_text(arena, finding, "reason", grading->cell_refusal);
    if (grading->cell_declared.length > 0) {
        json_put_text(arena, finding, "name", grading->cell_declared);
    }
}
