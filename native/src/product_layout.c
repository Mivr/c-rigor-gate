#include "product_layout.h"

#include "buffer.h"
#include "layout_text.h"
#include "pycheck.h"
#include "pyrepr.h"
#include "regex.h"

#include <string.h>

static const char *const always_excluded[] = {"**/.buckconfig*", "**/.buckconfig*/**", "**/.buckroot", "**/*.bzl", "tools/**",
                                              "third_party/**", "toolchains/**", "prelude/**", "none/**", "gate/**", "**/.git*",
                                              "**/.git*/**", "**/buck-out", "**/buck-out/**"};
static const char *const build_names[] = {"buck", "targets", "package"};
static const char *const code_extensions[] = {"c", "h", "inc", "def", "cc", "cpp", "cxx", "c++", "hpp", "hh", "hxx",
                                              "ipp", "tpp", "inl", "s", "asm", "i", "ii", "ld", "lds"};

static bool refuse(struct judge_context *context, const char *message)
{
    return judge_internal_error(context, text_of(message));
}

static bool compile_list(struct judge_context *context, const struct json_value *value, struct layout_globs *globs)
{
    globs->items = arena_allocate(context->arena, (value->count + 1) * sizeof *globs->items);
    globs->count = value->count;
    for (size_t i = 0; i < value->count; i++) {
        globs->items[i].pattern = value->items[i]->string;
        if (!glob_compile(context->arena, value->items[i]->string, &globs->items[i].glob, context->failure)) {
            return false;
        }
    }
    return true;
}

static bool glob_list(struct judge_context *context, const struct json_value *layout, const char *key, struct layout_globs *globs)
{
    const struct json_value *value = json_get_literal(layout, key);
    globs->count = 0;
    if (value == NULL) {
        bool required = strcmp(key, "include") == 0;
        return !required || refuse(context, "product.toml: [layout] is missing 'include'");
    }
    if (!json_is_string_list(value)) {
        return refuse(context, strcmp(key, "include") == 0 ? "product.toml: layout.include must be a list of strings"
                                                           : "product.toml: layout.exclude must be a list of strings");
    }
    return compile_list(context, value, globs);
}

static bool top_keys(struct judge_context *context, const struct json_value *table)
{
    static const char *const names[] = {"name", "layout"};
    return pycheck_exact_keys(table, (struct name_list){names, 2}) ||
           refuse(context, "product.toml: keys must be exactly ['layout', 'name']");
}

static bool name_ok(struct judge_context *context, const struct json_value *name)
{
    if (name->kind == JSON_STRING && regex_matches(context->arena, "[a-z0-9][a-z0-9-]*", name->string)) {
        return true;
    }
    return judge_error_value(context, "product.toml: bad name ", name);
}

bool product_load_deeper(struct judge_context *context, const char *path, size_t extra_frames, struct product_config *config)
{
    struct json_value *table = NULL;
    if (!judge_read_toml(context, path, extra_frames, &table) || !top_keys(context, table) ||
        !name_ok(context, json_get_literal(table, "name"))) {
        return false;
    }
    config->name = json_get_literal(table, "name")->string;
    const struct json_value *layout = json_get_literal(table, "layout");
    static const char *const layout_names[] = {"include", "exclude"};
    if (!pycheck_only_keys(layout, (struct name_list){layout_names, 2})) {
        return refuse(context, "product.toml: [layout] holds only ['exclude', 'include']");
    }
    if (!glob_list(context, layout, "include", &config->include)) {
        return false;
    }
    if (config->include.count == 0) {
        return refuse(context, "product.toml: layout.include is empty");
    }
    return glob_list(context, layout, "exclude", &config->exclude);
}

bool product_load(struct judge_context *context, const char *path, struct product_config *config)
{
    return product_load_deeper(context, path, 0, config);
}

bool layout_globs_match(const struct layout_globs *globs, struct path_parts parts)
{
    for (size_t i = 0; i < globs->count; i++) {
        if (glob_matches(&globs->items[i].glob, parts)) {
            return true;
        }
    }
    return false;
}

struct layout_globs layout_always(struct arena *arena)
{
    size_t count = sizeof always_excluded / sizeof always_excluded[0];
    struct layout_globs globs = {arena_allocate(arena, count * sizeof(struct layout_glob)), count};
    struct failure ignored;
    failure_clear(&ignored);
    for (size_t i = 0; i < count; i++) {
        globs.items[i].pattern = text_of(always_excluded[i]);
        glob_compile(arena, globs.items[i].pattern, &globs.items[i].glob, &ignored);
    }
    return globs;
}

static struct text base_name(struct arena *arena, struct text path)
{
    struct text base = text_after_last(layout_lower(arena, path), '/');
    while (base.length > 0 && (base.bytes[base.length - 1] == '.' || base.bytes[base.length - 1] == ' ')) {
        base.length--;
    }
    return base;
}

static bool build_base(struct text base)
{
    for (size_t i = 0; i < sizeof build_names / sizeof build_names[0]; i++) {
        struct text name = text_of(build_names[i]);
        if (text_equal(base, name) || (text_starts_with(base, name) && base.length > name.length && base.bytes[name.length] == '.')) {
            return true;
        }
    }
    return false;
}

bool layout_is_build_file(struct arena *arena, struct text path)
{
    return build_base(base_name(arena, path));
}

bool layout_is_code_name(struct arena *arena, struct text path)
{
    struct text base = base_name(arena, path);
    if (build_base(base)) {
        return true;
    }
    if (memchr(base.bytes, '.', base.length) == NULL) {
        return false;
    }
    struct text extension = text_after_last(base, '.');
    for (size_t i = 0; i < sizeof code_extensions / sizeof code_extensions[0]; i++) {
        if (text_is(extension, code_extensions[i])) {
            return true;
        }
    }
    return false;
}

bool layout_is_gate_excluded(struct arena *arena, const struct layout_globs *always, struct text path)
{
    return layout_globs_match(always, glob_split_path(arena, path)) ||
           layout_globs_match(always, glob_split_path(arena, layout_lower(arena, path)));
}

bool layout_copies(struct arena *arena, const struct product_config *config, const struct layout_globs *always, struct text path)
{
    struct path_parts parts = glob_split_path(arena, path);
    return layout_globs_match(&config->include, parts) && !layout_globs_match(always, parts) &&
           !layout_globs_match(&config->exclude, parts);
}
