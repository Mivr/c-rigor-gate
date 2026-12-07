#include "buckfiles.h"

#include "layout_text.h"
#include "pycheck.h"

#include <string.h>

struct macro_words {
    const char *macro;
    const char *words;
};

static const char *const macros[] = {"c_library", "c_binary", "c_test", "c_fuzz", "c_sim", "c_catalog",
                                     "c_embed", "c_enum", "c_event_module", "c_android_so", "c_apk", "c_wasm"};
static const char common_words[] = " name srcs headers deps visibility ";
static const struct macro_words known_words[] = {
    {"c_apk", " name visibility so package label version_code version_name orientation permissions assets java_srcs java_classes "
              "java_packages res_xml application_class receivers launch_mode lock_task_mode exclude_from_recents "
              "soft_input_mode categories "},
    {"c_catalog", " name visibility deps pots po langs source_lang symbol runtime names "},
    {"c_embed", " name visibility src symbol max_bytes nul "},
    {"c_enum", " name visibility symbol values "},
    {"c_event_module", " name srcs headers deps exported_deps visibility module contract includes catalogs state scratch slots handles "
                       "selectors reads "},
    {"c_wasm", " name visibility deps exports stack_bytes memory_pages "},
    {"c_library", " name srcs headers deps visibility system_libs exported_deps "},
    {"c_fuzz", " name srcs headers deps visibility corpus runs "},
    {"c_test", " name srcs headers deps visibility threads "},
    {"c_sim", " name srcs headers deps visibility seeds run_ms shards "},
    {"c_android_so", " name srcs headers deps visibility system_libs exports "},
};

struct text buck_macro(struct text name)
{
    for (size_t i = 0; i < sizeof macros / sizeof macros[0]; i++) {
        if (text_is(name, macros[i])) {
            return text_of(macros[i]);
        }
    }
    return text_of("");
}

static bool is_macro(struct text name)
{
    return buck_macro(name).length > 0;
}

static bool known_keyword(struct arena *arena, struct text macro, struct text argument)
{
    const char *words = common_words;
    for (size_t i = 0; i < sizeof known_words / sizeof known_words[0]; i++) {
        if (text_is(macro, known_words[i].macro)) {
            words = known_words[i].words;
        }
    }
    struct buffer wanted;
    buffer_start(&wanted, arena);
    buffer_add_byte(&wanted, ' ');
    buffer_add_text(&wanted, argument);
    buffer_add(&wanted, " ", 2);
    return memchr(argument.bytes, '\0', argument.length) == NULL && strstr(words, wanted.bytes) != NULL;
}

static void load_findings(const struct buck_site *site, const struct py_node *call)
{
    size_t positional = buck_positional(call);
    bool fine = positional >= 1 && buck_keyword_count(call) == 0;
    for (size_t i = 0; fine && i < positional; i++) {
        const struct py_node *argument = call->items[1 + i];
        fine = buck_is_string(argument) && (i == 0 ? text_is(argument->text, "@gate//rules:c.bzl") : is_macro(argument->text));
    }
    if (!fine) {
        buck_finding(site, "bad-load", NULL, NULL);
    }
}

static bool third_party_label(struct text label)
{
    static const char prefix[] = "//third_party";
    size_t length = sizeof prefix - 1;
    return label.length > length && memcmp(label.bytes, prefix, length) == 0 &&
           (label.bytes[length] == '/' || label.bytes[length] == ':');
}

enum dep_issue { DEP_FINE, DEP_TEST_ONLY, DEP_REFUSED };

static enum dep_issue label_issue(const struct buck_site *site, struct text macro, struct text label)
{
    static const char *const runtime_labels[] = {"gate//rt:require", "gate//rt:conv"};
    static const char *const require_macros[] = {"c_library", "c_binary", "c_test"};
    const struct buck_walk *walk = site->walk;
    if (pycheck_name_in(label, (struct name_list){runtime_labels, 2}) && pycheck_name_in(macro, (struct name_list){require_macros, 3})) {
        return DEP_FINE;
    }
    if (text_set_has(walk->allowed, label) || (text_is(macro, "c_test") && text_set_has(walk->test_allowed, label))) {
        return DEP_FINE;
    }
    if (text_set_has(walk->test_allowed, label)) {
        return DEP_TEST_ONLY;
    }
    return !regex_fullmatch(&walk->patterns.dep_label, label) || third_party_label(label) ? DEP_REFUSED : DEP_FINE;
}

static const char *dep_problem(const struct buck_site *site, struct text macro, const struct py_node *keyword)
{
    const struct py_node *value = keyword->items[0];
    bool runtime = text_is(keyword->text, "runtime");
    if (!runtime && value->kind != PY_LIST) {
        return "dep";
    }
    size_t count = runtime ? 1 : value->count;
    bool test_only = false;
    for (size_t i = 0; i < count; i++) {
        enum dep_issue found = label_issue(site, macro, runtime ? value->text : value->items[i]->text);
        if (found == DEP_REFUSED) {
            return "dep";
        }
        test_only = test_only || found == DEP_TEST_ONLY;
    }
    return test_only ? "test-only-dep" : NULL;
}

static const char *keyword_problem(const struct buck_site *site, struct text macro, const struct py_node *keyword)
{
    struct arena *arena = site->walk->context->arena;
    if (!keyword->has_text || !known_keyword(arena, macro, keyword->text)) {
        return "keyword";
    }
    if (!buck_value_ok(&site->walk->patterns, macro, keyword)) {
        return "value";
    }
    bool runtime = text_is(keyword->text, "runtime");
    if (runtime && !buck_is_string(keyword->items[0])) {
        return "value";
    }
    if (runtime || text_is(keyword->text, "deps") || text_is(keyword->text, "exported_deps")) {
        return dep_problem(site, macro, keyword);
    }
    return NULL;
}

static void call_findings(const struct buck_site *site, const struct py_node *call)
{
    const struct py_node *function = call->items[0];
    if (function->kind != PY_NAME || !is_macro(function->text)) {
        buck_finding(site, "bad-call", NULL, NULL);
        return;
    }
    if (buck_positional(call) > 0) {
        buck_finding(site, "bad-argument", "why", "positional");
    }
    for (size_t i = 0; i < buck_keyword_count(call); i++) {
        const char *why = keyword_problem(site, function->text, buck_keyword_at(call, i));
        if (why != NULL) {
            buck_finding(site, "bad-argument", "why", why);
        }
    }
}

struct keyword_strings {
    const struct py_node *const *items;
    size_t count;
};

static struct keyword_strings keyword_strings(const struct py_node *call, const char *name)
{
    for (size_t i = 0; i < buck_keyword_count(call); i++) {
        const struct py_node *keyword = buck_keyword_at(call, i);
        if (!keyword->has_text || !text_is(keyword->text, name)) {
            continue;
        }
        const struct py_node *value = keyword->items[0];
        if (buck_is_string(value)) {
            return (struct keyword_strings){(const struct py_node *const *)keyword->items, 1};
        }
        if (buck_is_string_list(value)) {
            return (struct keyword_strings){(const struct py_node *const *)value->items, value->count};
        }
    }
    return (struct keyword_strings){NULL, 0};
}

static void add_owners(struct buffer *owners, struct text directory, const struct py_node *call)
{
    struct keyword_strings names = keyword_strings(call, "name");
    for (size_t i = 0; i < names.count; i++) {
        struct buck_owner owner = {directory, names.items[i]->text};
        buffer_add(owners, (const char *)&owner, sizeof owner);
    }
}

static void add_references(const struct buck_site *site, struct buffer *references, struct keyword_strings labels, bool checked)
{
    for (size_t i = 0; i < labels.count; i++) {
        struct buck_reference reference = {site->path, site->line, labels.items[i]->text};
        if (!checked || regex_fullmatch(&site->walk->patterns.dep_label, reference.label)) {
            buffer_add(references, (const char *)&reference, sizeof reference);
        }
    }
}

static void add_dependencies(const struct buck_site *site, const struct py_node *call, bool catalog)
{
    struct buffer *calls = &site->walk->calls;
    add_references(site, calls, keyword_strings(call, "deps"), true);
    add_references(site, calls, keyword_strings(call, "exported_deps"), true);
    if (catalog) {
        add_references(site, calls, keyword_strings(call, "runtime"), true);
    }
}

static void register_call(const struct buck_site *site, const struct py_node *call)
{
    static const char *const outputs[] = {"c_test", "c_android_so", "c_apk", "c_wasm"};
    struct buck_walk *walk = site->walk;
    struct text macro = call->items[0]->text;
    struct text directory = layout_dirname(site->path);
    if (pycheck_name_in(macro, (struct name_list){outputs, 4})) {
        add_owners(&walk->tests, directory, call);
    }
    if (text_is(macro, "c_android_so")) {
        add_owners(&walk->sos, site->path, call);
    }
    if (text_is(macro, "c_apk")) {
        add_references(site, &walk->so_references, keyword_strings(call, "so"), false);
    }
    if (text_is(macro, "c_sim")) {
        add_owners(&walk->sims, directory, call);
    }
    add_dependencies(site, call, text_is(macro, "c_catalog"));
    add_owners(&walk->names, directory, call);
    add_references(site, &walk->structures, keyword_strings(call, "name"), false);
}

static bool is_call_statement(const struct py_node *statement)
{
    return statement->kind == PY_EXPR && statement->items[0]->kind == PY_CALL;
}

static void call_statement(const struct buck_site *site, const struct py_node *call, size_t *loads)
{
    if (buck_name_is(call->items[0], "load")) {
        load_findings(site, call);
        *loads += 1;
        if (*loads > 1) {
            buck_finding(site, "extra-load", NULL, NULL);
        }
        return;
    }
    call_findings(site, call);
    if (call->items[0]->kind == PY_NAME && is_macro(call->items[0]->text)) {
        register_call(site, call);
    }
}

void buck_statements(struct buck_walk *walk, struct text path, const struct py_node *module)
{
    size_t loads = 0;
    for (size_t i = 0; i < module->count; i++) {
        const struct py_node *statement = module->items[i];
        struct buck_site site = {walk, path, statement->line};
        if (is_call_statement(statement)) {
            call_statement(&site, statement->items[0], &loads);
        } else {
            buck_finding(&site, "bad-statement", "kind", py_kind_name(statement->kind));
        }
    }
}
