#include "tree_config.h"

#include "pyrepr.h"
#include "pytext.h"

#include <string.h>

enum { CELL_LENGTH = 32, IMAGE_DIGITS = 64 };

static const char image_prefix[] = "sha256:";
static const char *const reserved[] = {"project",  "gate",   "toolchains",    "prelude", "none",  "config", "ovr_config",
                                       "fbcode",   "fbsource", "fbcode_macros", "buck",    "grade", "cache"};
static const char before_cell[] = "[cells]\n  project = .\n  ";
static const char after_cell[] = "\n"
                                 "  gate = gate\n"
                                 "  toolchains = gate/toolchains\n"
                                 "  prelude = prelude\n"
                                 "  none = none\n\n"
                                 "[cell_aliases]\n"
                                 "  config = prelude\n"
                                 "  ovr_config = prelude\n"
                                 "  fbcode = none\n"
                                 "  fbsource = none\n"
                                 "  fbcode_macros = none\n"
                                 "  buck = none\n\n"
                                 "[external_cells]\n"
                                 "  prelude = bundled\n\n"
                                 "[project]\n"
                                 "  ignore = .git, buck-out, cache\n\n"
                                 "[build]\n"
                                 "  execution_platforms = toolchains//:platforms\n\n";
static const char gate_keys[] = "\n\n"
                                "[rigor]\n"
                                "  sim_salt =\n"
                                "  sim_soak_days = 0\n"
                                "  grade_root = project//grade\n"
                                "  tools = project//grade/tools\n\n"
                                "[buck2]\n"
                                "  file_watcher = fs_hash_crawler\n"
                                "  default_allow_cache_upload = false\n\n"
                                "[parser]\n"
                                "  target_platform_detector_spec = target:";

static bool is_name(struct text cell)
{
    static const char allowed[] = "abcdefghijklmnopqrstuvwxyz0123456789_";
    bool good = cell.length > 0 && cell.length <= CELL_LENGTH && cell.bytes[0] >= 'a' && cell.bytes[0] <= 'z';
    for (size_t i = 0; good && i < cell.length; i++) {
        good = memchr(allowed, cell.bytes[i], sizeof allowed - 1) != NULL;
    }
    return good;
}

bool tree_config_is_cell_name(struct text cell)
{
    bool good = is_name(cell);
    for (size_t i = 0; good && i < sizeof reserved / sizeof reserved[0]; i++) {
        good = !text_is(cell, reserved[i]);
    }
    return good;
}

bool tree_config_check_cell(const struct grading *grading, struct text cell)
{
    return tree_config_is_cell_name(cell) || grading_refuse(grading, "not a product cell name: ", cell);
}

static bool is_image(struct text value)
{
    bool good = text_starts_with(value, text_of(image_prefix)) && value.length == sizeof image_prefix - 1 + IMAGE_DIGITS;
    for (size_t i = sizeof image_prefix - 1; good && i < value.length; i++) {
        good = memchr("0123456789abcdef", value.bytes[i], 16) != NULL;
    }
    return good;
}

struct json_value *tree_config_worker_image(struct arena *arena, struct text gate_config)
{
    struct list lines = pytext_split_on(arena, gate_config, '\n');
    struct text section = text_of("");
    struct text image = text_of("");
    size_t found = 0;
    for (size_t i = 0; i < lines.count; i++) {
        struct text line = pytext_strip(list_text(&lines, i));
        size_t equals = text_find(line, text_of("="), 0);
        if (text_starts_with(line, text_of("["))) {
            section = line;
        } else if (text_is(section, "[rbe]") && text_is(pytext_strip(text_slice(line, 0, equals)), "worker_image_digest")) {
            image = equals < line.length ? pytext_strip(text_from(line, equals + 1)) : text_of("");
            found++;
        }
    }
    return found == 1 && is_image(image) ? json_string(arena, image) : json_new(arena, JSON_NULL);
}

static size_t section_end(const struct list *lines, size_t start)
{
    size_t end = start + 1;
    while (end < lines->count && !text_starts_with(pytext_strip(list_text(lines, end)), text_of("["))) {
        end++;
    }
    while (end > start + 1 && list_text(lines, end - 1).length == 0) {
        end--;
    }
    return end;
}

static bool add_section(const struct grading *grading, struct buffer *out, const struct list *lines, const char *header)
{
    size_t start = 0;
    while (start < lines->count && !text_is(pytext_strip(list_text(lines, start)), header)) {
        start++;
    }
    if (start == lines->count) {
        return grading_refuse(grading, "gate .buckconfig has no section ", text_of(header));
    }
    for (size_t i = start; i < section_end(lines, start); i++) {
        buffer_add_text(out, list_text(lines, i));
        buffer_add_byte(out, '\n');
    }
    buffer_add_byte(out, '\n');
    return true;
}

bool tree_config_text(const struct grading *grading, struct text gate_config, struct text *text)
{
    struct list lines = pytext_split_on(grading->arena, gate_config, '\n');
    const struct json_value *image = tree_config_worker_image(grading->arena, gate_config);
    struct buffer out;
    buffer_start(&out, grading->arena);
    buffer_add_string(&out, before_cell);
    buffer_add_text(&out, grading->options.cell);
    buffer_add_string(&out, " = ");
    buffer_add_text(&out, grading->options.cell);
    buffer_add_string(&out, after_cell);
    if (!add_section(grading, &out, &lines, "[buck2_re_client]") || !add_section(grading, &out, &lines, "[http]")) {
        return false;
    }
    buffer_add_string(&out, "[rbe]\n  cache_only = false\n  worker_image_digest = ");
    buffer_add_text(&out, image->kind == JSON_STRING ? image->string : text_of(""));
    buffer_add_string(&out, gate_keys);
    buffer_add_text(&out, grading->options.cell);
    buffer_add_string(&out, "//...->toolchains//:linux_release\n");
    *text = buffer_text(&out);
    return true;
}
