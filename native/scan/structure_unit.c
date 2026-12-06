#include "structure.h"

#include "file_io.h"
#include "json_read.h"
#include "process.h"
#include "pytext.h"
#include "tool.h"
#include "unit_structure.h"
#include "utf8.h"

#include <stdio.h>
#include <string.h>

enum unit_option {
    LABEL,
    SOURCE,
    OUTPUT,
    SYSTEM_ROOT,
    VENDOR_MARKER,
    GATE_MARKER,
    SYNTAX_TREE,
    INCLUDE_LIST,
    SCANNER,
    PRODUCT_CELL,
    PRODUCT_ROOT,
    CONTRACT,
    GLUE,
    ONLY_FACTS,
    OPTION_COUNT
};

static const struct option option_table[OPTION_COUNT] = {
    [LABEL] = {"--label", 1, true, {NULL, 0, 0}},
    [SOURCE] = {"--src", 1, true, {NULL, 0, 0}},
    [OUTPUT] = {"--out", 1, true, {NULL, 0, 0}},
    [SYSTEM_ROOT] = {"--system-root", 1, false, {NULL, 0, 0}},
    [VENDOR_MARKER] = {"--vendor-marker", 1, false, {NULL, 0, 0}},
    [GATE_MARKER] = {"--gate-marker", 1, false, {NULL, 0, 0}},
    [SYNTAX_TREE] = {"--ast", 1, false, {NULL, 0, 0}},
    [INCLUDE_LIST] = {"--include-list", 1, false, {NULL, 0, 0}},
    [SCANNER] = {"--cscan", 1, true, {NULL, 0, 0}},
    [PRODUCT_CELL] = {"--product-cell", 1, true, {NULL, 0, 0}},
    [PRODUCT_ROOT] = {"--product-root", 1, true, {NULL, 0, 0}},
    [CONTRACT] = {"--contract", 1, false, {NULL, 0, 0}},
    [GLUE] = {"--glue", 1, false, {NULL, 0, 0}},
    [ONLY_FACTS] = {"--only-facts", 1, false, {NULL, 0, 0}},
};

struct dump {
    struct text tree;
    struct text include_text;
};

bool structure_files_open(struct unit_files *files, struct work work, const struct file_request *request)
{
    struct names *names = arena_allocate(work.arena, sizeof *names);
    struct file_rules *rules = arena_allocate(work.arena, sizeof *rules);
    memset(files, 0, sizeof *files);
    files->work = work;
    files->names = names;
    files->rules = rules;
    names_open(names, work.arena);
    if (!file_rules_open(work, request, rules)) {
        return false;
    }
    rules->vendor_markers = request->vendor_markers;
    return file_rules_open_product(work, request, rules);
}

static bool fail_compiler(struct work work, const struct finished_process *finished)
{
    struct text errors = pytext_decode(work.arena, finished->errors);
    struct buffer message;
    fwrite(errors.bytes, 1, errors.length, stderr);
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "clang failed with status ");
    buffer_add_signed(&message, finished->return_code);
    return work_fail(work, "ScanError", &message);
}

static bool run_compiler(struct work work, struct list *command, struct text source, struct dump *dump)
{
    static const char *const flags[] = {"-Xclang", "-ast-dump=json", "-fsyntax-only", "-H"};
    struct finished_process finished;
    for (size_t i = 0; i < sizeof flags / sizeof flags[0]; i++) {
        list_add_text(work.arena, command, text_of(flags[i]));
    }
    list_add_text(work.arena, command, source);
    if (!process_run(work, command, &finished)) {
        return false;
    }
    if (finished.return_code != 0) {
        return fail_compiler(work, &finished);
    }
    dump->tree = finished.output;
    dump->include_text = pytext_decode(work.arena, finished.errors);
    return true;
}

static bool read_include_list(struct work work, const char *path, struct text *include_text)
{
    if (path == NULL) {
        return work_fail_literal(work, "TypeError", "expected str, bytes or os.PathLike object, not NoneType");
    }
    return file_read(work.arena, path, include_text, work.failure) && utf8_require_valid(work.arena, *include_text, work.failure);
}

static bool read_request(struct work work, const struct option *options, struct list *command, struct unit_request *request)
{
    struct dump dump = {{NULL, 0}, {NULL, 0}};
    struct json_value *document = NULL;
    const char *tree = option_string(&options[SYNTAX_TREE]);
    bool ran = command->count > 0;
    request->source_path = text_of(option_string(&options[SOURCE]));
    if (ran ? !run_compiler(work, command, request->source_path, &dump) : !file_read(work.arena, tree, &dump.tree, work.failure)) {
        return false;
    }
    if (!json_parse_loose_bytes(work.arena, dump.tree, &document, work.failure)) {
        return false;
    }
    if (!ran && !read_include_list(work, option_string(&options[INCLUDE_LIST]), &dump.include_text)) {
        return false;
    }
    request->document = document;
    request->include_text = dump.include_text;
    return true;
}

static bool is_kept(struct text key, const struct list *kept)
{
    for (size_t i = 0; i < kept->count; i++) {
        if (text_equal(key, list_text(kept, i))) {
            return true;
        }
    }
    return false;
}

static void keep_only(struct arena *arena, struct json_value *facts, const struct list *kept)
{
    if (kept->count > 0) {
        json_put_literal(arena, facts, "generated", json_boolean(arena, true));
    }
    for (size_t i = 0; kept->count > 0 && i < facts->count; i++) {
        struct json_member *member = &facts->members[i];
        if (member->value->kind == JSON_ARRAY && !is_kept(member->key, kept)) {
            member->value = json_new(arena, JSON_ARRAY);
        }
    }
}

static bool scan_unit(struct work work, const struct option *options, struct list *command)
{
    struct unit_scan *scan = arena_allocate(work.arena, sizeof *scan);
    struct unit_files files;
    struct unit_request request;
    struct json_value *facts = NULL;
    const struct file_request rules = {
        options[SYSTEM_ROOT].values,           options[VENDOR_MARKER].values,         options[GATE_MARKER].values,
        option_string(&options[PRODUCT_CELL]), option_string(&options[PRODUCT_ROOT]), option_string(&options[OUTPUT]),
    };
    if (!structure_files_open(&files, work, &rules) || !read_request(work, options, command, &request)) {
        return false;
    }
    request.contract = (struct contract_request){&options[CONTRACT].values, &options[GLUE].values};
    memset(scan, 0, sizeof *scan);
    scan->work = work;
    scan->files = &files;
    if (!unit_structure(scan, &request, &facts)) {
        return false;
    }
    keep_only(work.arena, facts, &options[ONLY_FACTS].values);
    return tool_write_json(work, option_string(&options[OUTPUT]), facts);
}

static bool parse_options(struct work work, struct option *options, int argument_count, char **arguments)
{
    struct argument_parser parser = {"structure_scan.py unit", options, OPTION_COUNT, NULL, {NULL, 0, 0}, "structure_scan.py"};
    return arguments_parse(work, &parser, argument_count, arguments);
}

bool structure_unit(struct work work, int argument_count, char **arguments)
{
    struct option *options = arena_allocate(work.arena, sizeof option_table);
    int separator = find_separator(argument_count, arguments);
    struct list command = {NULL, 0, 0};
    memcpy(options, option_table, sizeof option_table);
    if (!parse_options(work, options, separator, arguments)) {
        return false;
    }
    for (int i = separator + 1; i < argument_count; i++) {
        list_add_text(work.arena, &command, text_of(arguments[i]));
    }
    const char *tree = option_string(&options[SYNTAX_TREE]);
    bool has_tree = tree != NULL && tree[0] != '\0';
    if (has_tree == (command.count > 0)) {
        return work_fail_literal(work, "ScanError", "give either a clang command after -- or --ast with --include-list");
    }
    return scan_unit(work, options, &command);
}
