#include "semantic_table.h"

#include "pycheck.h"

#include <string.h>

struct keyword_entry {
    const char *name;
    const char *extension;
};

static const struct keyword_entry guarded_keywords[] = {
    {"register", "register"}, {"restrict", "restrict"},   {"__restrict", "restrict"}, {"__restrict__", "restrict"},
    {"_Noreturn", "noreturn"}, {"typeof", "typeof"},      {"__typeof", "typeof"},     {"__typeof__", "typeof"},
    {"__auto_type", "auto_type"}, {"[static", "static_array"},
};
static const char *const forbidden_attributes[] = {
    "optnone", "no_instrument_function", "no_profile_instrument_function", "disable_sanitizer_instrumentation",
    "no_sanitize", "no_sanitize_address", "no_sanitize_memory", "no_sanitize_thread", "no_address_safety_analysis",
    "no_stack_protector", "weak", "weakref", "alias", "ifunc", "constructor", "destructor", "section", "used",
    "visibility", "naked"};
static const char *const guarded_attributes[] = {"packed", "aligned", "cleanup", "noreturn"};
static const struct keyword_entry forbidden_identifiers[] = {
    {"asm", "inline-asm"}, {"__asm", "inline-asm"}, {"__asm__", "inline-asm"}, {"goto", "goto"}, {"&&", "goto"}, {"_Pragma", "pragma-operator"},
    {"__pragma", "pragma-operator"}, {"__extension__", "extension-keyword"}};
static const char *const builtin_prefixes[] = {"__builtin_", "__sync_", "__atomic_", "__c11_atomic_", "__opencl_atomic_",
                                               "__hip_atomic_", "__scoped_atomic_"};
static const char *const builtin_names[] = {"alloca", "__alloca", "_alloca", "__arithmetic_fence", "__rdtsc",
                                            "__xray_customevent", "__xray_typedevent", "_mm_clflush", "_mm_getcsr",
                                            "_mm_lfence", "_mm_mfence", "_mm_pause", "_mm_prefetch", "_mm_setcsr",
                                            "_mm_sfence"};
static const char *const allowed_builtins[] = {"__builtin_offsetof", "__builtin_add_overflow", "__builtin_sub_overflow",
                                               "__builtin_mul_overflow"};
static const char *const vararg_builtins[] = {"__builtin_va_start", "__builtin_va_arg", "__builtin_va_end", "__builtin_va_copy"};
static const char *const banned_builtins[] = {"alloca", "__alloca", "_alloca"};
static const struct keyword_entry symbol_builtins[] = {{"__builtin_setjmp", "setjmp"}, {"__builtin_longjmp", "longjmp"}};
static const char *const feature_test_macros[] = {
    "_POSIX_C_SOURCE", "_POSIX_SOURCE", "_XOPEN_SOURCE", "_XOPEN_SOURCE_EXTENDED", "_GNU_SOURCE", "_DEFAULT_SOURCE",
    "_BSD_SOURCE", "_SVID_SOURCE", "_ISOC99_SOURCE", "_ISOC11_SOURCE", "_ISOC2X_SOURCE", "_LARGEFILE_SOURCE",
    "_LARGEFILE64_SOURCE", "_FILE_OFFSET_BITS", "_TIME_BITS", "_ATFILE_SOURCE", "_REENTRANT", "_THREAD_SAFE",
    "__STDC_WANT_LIB_EXT1__", "__STDC_WANT_IEC_60559_BFP_EXT__", "__STDC_WANT_IEC_60559_FUNCS_EXT__"};
static const struct keyword_entry shape_facts[] = {{"#macro-shape ", "macro-shape"}, {"#undef-product ", "undef-product-macro"}};
static const char *const exempt_kinds[] = {"c_test", "c_fuzz"};

static bool starts_with_any(struct text name, const char *const *prefixes, size_t count)
{
    for (size_t i = 0; i < count; i++) {
        if (text_starts_with(name, text_of(prefixes[i]))) {
            return true;
        }
    }
    return false;
}

static const char *lookup(const struct keyword_entry *entries, size_t count, struct text name)
{
    for (size_t i = 0; i < count; i++) {
        if (text_is(name, entries[i].name)) {
            return entries[i].extension;
        }
    }
    return NULL;
}

static bool listed(struct text name, const char *const *names, size_t count)
{
    struct name_list list = {names, count};
    return pycheck_name_in(name, list);
}

const char *semantic_guarded_keyword(struct text name)
{
    return lookup(guarded_keywords, sizeof guarded_keywords / sizeof guarded_keywords[0], name);
}

bool semantic_kind_exempt(struct text kind)
{
    return listed(kind, exempt_kinds, 2);
}

bool semantic_is_shape_fact(struct text name)
{
    return text_starts_with(name, text_of(shape_facts[0].name)) || text_starts_with(name, text_of(shape_facts[1].name));
}

struct text semantic_normalise_attribute(struct text name)
{
    bool wrapped = name.length > 4 && text_starts_with(name, text_of("__")) && memcmp(name.bytes + name.length - 2, "__", 2) == 0;
    struct text inner = {name.bytes + 2, name.length - 4};
    return wrapped ? inner : name;
}

bool semantic_attribute_guarded(struct text name)
{
    return listed(name, guarded_attributes, sizeof guarded_attributes / sizeof guarded_attributes[0]);
}

bool semantic_attribute_forbidden(struct text name)
{
    return listed(name, forbidden_attributes, sizeof forbidden_attributes / sizeof forbidden_attributes[0]);
}

bool semantic_extension_allowed(const char *extension, const struct policy_module *module)
{
    return module != NULL && text_set_has(&module->allow_extensions, text_of(extension));
}

static bool macro_allowed(struct text name)
{
    const char *space = memchr(name.bytes, ' ', name.length);
    struct text macro = {space + 1, name.length - (size_t)(space + 1 - name.bytes)};
    return listed(macro, feature_test_macros, sizeof feature_test_macros / sizeof feature_test_macros[0]);
}

static bool may_reference(const struct semantic_subject *subject, const char *symbol)
{
    if (text_set_has(&subject->policy->deny, text_of(symbol))) {
        return text_set_has(&subject->module->deny_exempt, text_of(symbol));
    }
    return text_set_has(&subject->module->allow, text_of(symbol));
}

static const char *policy_builtin_rule(const struct semantic_subject *subject, bool *decided)
{
    struct text name = subject->name;
    const char *symbol = lookup(symbol_builtins, 2, name);
    *decided = true;
    if (symbol != NULL) {
        return subject->module != NULL && may_reference(subject, symbol) ? NULL : "forbidden-builtin";
    }
    if (listed(name, policy_guarded_builtins, POLICY_GUARDED_BUILTIN_COUNT)) {
        return subject->module != NULL && text_set_has(&subject->module->allow_builtins, name) ? NULL : "forbidden-builtin";
    }
    *decided = false;
    return NULL;
}

static const char *builtin_rule(const struct semantic_subject *subject)
{
    struct text name = subject->name;
    bool decided = false;
    if (listed(name, banned_builtins, 3) || text_starts_with(name, text_of("__builtin_alloca"))) {
        return "banned-builtin";
    }
    const char *rule = policy_builtin_rule(subject, &decided);
    if (decided) {
        return rule;
    }
    if (listed(name, allowed_builtins, 4)) {
        return NULL;
    }
    if (listed(name, vararg_builtins, 4)) {
        return semantic_kind_exempt(subject->kind) ? NULL : "forbidden-builtin";
    }
    return "forbidden-builtin";
}

static const char *fixed_rule(struct text name)
{
    const char *rule = lookup(forbidden_identifiers, sizeof forbidden_identifiers / sizeof forbidden_identifiers[0], name);
    if (rule != NULL) {
        return rule;
    }
    if (text_is(name, "rigor_require") || text_is(name, "#define rigor_require") || text_is(name, "#undef rigor_require")) {
        return "reserved-identifier";
    }
    for (size_t i = 0; i < 2 && rule == NULL; i++) {
        rule = text_starts_with(name, text_of(shape_facts[i].name)) ? shape_facts[i].extension : NULL;
    }
    return rule;
}

static const char *named_rule(struct text name, bool *decided)
{
    const char *rule = fixed_rule(name);
    *decided = true;
    if (rule != NULL) {
        return rule;
    }
    if (text_starts_with(name, text_of("#define ")) || text_starts_with(name, text_of("#undef "))) {
        return macro_allowed(name) ? NULL : "reserved-macro";
    }
    *decided = text_starts_with(name, text_of("#include "));
    return *decided ? "block-scope-include" : NULL;
}

const char semantic_unknown[] = "";

const char *semantic_identifier_rule(struct semantic_subject subject)
{
    bool decided = false;
    const char *rule = named_rule(subject.name, &decided);
    if (decided) {
        return rule;
    }
    bool builtin = starts_with_any(subject.name, builtin_prefixes, sizeof builtin_prefixes / sizeof builtin_prefixes[0]) ||
                   listed(subject.name, builtin_names, sizeof builtin_names / sizeof builtin_names[0]);
    return builtin ? builtin_rule(&subject) : semantic_unknown;
}
