#include "fuzz.h"

#include "directory.h"
#include "test_only.h"

#include <string.h>

static struct text package_of(struct text label)
{
    size_t start = 0;
    for (size_t i = 0; i + 1 < label.length && start == 0; i++) {
        start = label.bytes[i] == '/' && label.bytes[i + 1] == '/' ? i + 2 : 0;
    }
    size_t end = start;
    while (end < label.length && label.bytes[end] != ':') {
        end++;
    }
    return (struct text){label.bytes + start, end - start};
}

static struct text source_of(struct text unit)
{
    bool object = unit.length > 2 && memcmp(unit.bytes + unit.length - 2, ".o", 2) == 0;
    return (struct text){unit.bytes, object ? unit.length - 2 : unit.length};
}

static bool file_is(struct text file, struct text package, struct text source)
{
    size_t length = source.length + (package.length > 0 ? package.length + 1 : 0);
    if (source.length == 0 || file.length < length) {
        return false;
    }
    const char *tail = file.bytes + file.length - length;
    bool boundary = file.length == length || tail[-1] == '/';
    if (package.length == 0) {
        return boundary && memcmp(tail, source.bytes, source.length) == 0;
    }
    bool in_package = memcmp(tail, package.bytes, package.length) == 0 && tail[package.length] == '/';
    return boundary && in_package && memcmp(tail + package.length + 1, source.bytes, source.length) == 0;
}

static bool module_has(const struct facts *module, struct text file)
{
    struct text package = package_of(module->label);
    for (size_t i = 0; i < module->unit_count; i++) {
        if (file_is(file, package, source_of(module->units[i].name))) {
            return true;
        }
    }
    return false;
}

static bool product_file(const struct fuzz_run *run, struct text file)
{
    const struct text_list *testkit = run->has_architecture ? &run->architecture.testkit : NULL;
    bool owned = false;
    for (size_t i = 0; i < run->facts.count; i++) {
        const struct facts *module = &run->facts.items[i];
        if (module_has(module, file)) {
            owned = true;
            if (!test_only_module(module, testkit)) {
                return true;
            }
        }
    }
    return !owned;
}

static bool reached_line(struct fuzz_run *run, struct text line, struct fuzz_result *result)
{
    if (line.length == 0) {
        return fuzz_fail(run->context, result->label, "an empty line in the list of reached files");
    }
    result->reached.items[result->reached.count++] = line;
    return true;
}

static size_t line_count(struct text text)
{
    size_t lines = 0;
    for (size_t i = 0; i < text.length; i++) {
        lines += text.bytes[i] == '\n';
    }
    return lines;
}

bool fuzz_reached_load(struct fuzz_run *run, const char *path, struct fuzz_result *result)
{
    struct text text;
    if (!path_lexists(path)) {
        return true;
    }
    if (!results_text(run->context, path, &text)) {
        return false;
    }
    result->reached.items = arena_allocate(run->context->arena, (line_count(text) + 2) * sizeof *result->reached.items);
    result->reached.count = 0;
    size_t start = 0;
    for (size_t i = 0; i < text.length; i++) {
        if (text.bytes[i] == '\n' && !reached_line(run, (struct text){text.bytes + start, i - start}, result)) {
            return false;
        }
        start = text.bytes[i] == '\n' ? i + 1 : start;
    }
    return start == text.length || reached_line(run, (struct text){text.bytes + start, text.length - start}, result);
}

void fuzz_growth_findings(struct fuzz_run *run, const struct fuzz_result *result)
{
    struct arena *arena = run->context->arena;
    if (!result->passed || result->reached.count == 0) {
        return;
    }
    for (size_t i = 0; i < result->reached.count; i++) {
        if (product_file(run, result->reached.items[i])) {
            return;
        }
    }
    struct json_value *finding = judge_finding(run->context, "fuzz-growth-test-only", SEVERITY_ERROR);
    json_put_literal(arena, finding, "target", json_string(arena, result->label));
    struct json_value *files = json_new(arena, JSON_ARRAY);
    for (size_t i = 0; i < result->reached.count; i++) {
        json_append(arena, files, json_string(arena, result->reached.items[i]));
    }
    json_put_literal(arena, finding, "files", files);
}
