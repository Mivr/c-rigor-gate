#include "patterns.h"

#include "buffer.h"
#include "entropy.h"
#include "unicode_normal.h"
#include "utf8.h"

#include <string.h>

struct pattern_spec {
    const char *name;
    const char *source;
    const char *exempt_suffix;
    bool secret;
    bool random;
    bool skip_own_name;
    const char *rest;
};

static const struct pattern_spec specs[] = {
    {"pragma-diagnostic", "#\\s*pragma\\s+(clang|GCC)\\s+(diagnostic|optimize|system_header)", "", false, false, false, ""},
    {"pragma-operator", "_Pragma\\s*\\(", "", false, false, false, ""},
    {"nolint", "NOLINT", "", false, false, false, ""},
    {"wno-flag", "-Wno-", "", false, false, false, ""},
    {"w-flag", "(?<![\\w-])-w\\b", "", false, false, false, ""},
    {"no-sanitize", "no_sanitize", "", false, false, false, ""},
    {"attribute-optnone", "__attribute__\\s*\\(\\(", "", false, false, false,
     "\\b_{0,2}(optnone|no_instrument_function|no_profile_instrument_functi"
     "on|disable_sanitizer_instrumentation|no_sanitize)_{0,2}\\b"},
    {"attribute-bracket", "\\[\\[", "", false, false, false,
     "\\b_{0,2}(optnone|no_instrument_function|no_profile_instrument_function|disable_sanit"
     "izer_instrumentation|no_sanitize)_{0,2}\\b"},
    {"trigraph", "\\?\\?[=/'()!<>-]", "", false, false, false, ""},
    {"line-directive", "#\\s*line\\b", "", false, false, false, ""},
    {"define-ndebug-assert", "#\\s*(define|undef)\\s+(assert|NDEBUG)\\b", "", false, false, false, ""},
    {"sanitize-address-macro", "__SANITIZE_ADDRESS__", "", false, false, false, ""},
    {"has-feature-sanitizer", "__has_feature\\s*\\(\\s*\\w*sanitizer", "", false, false, false, ""},
    {"getenv-gate", "getenv\\s*\\(\\s*\"(CI|GATE|RIGOR|BUCK|TEST)", "", false, false, false, ""},
    {"llvm-profile", "LLVM_PROFILE|__llvm_profile", "", false, false, false, ""},
    {"fuzzer-entry", "LLVMFuzzer", "_fuzz.c", false, false, false, ""},
    {"fno-sanitize", "-fno-sanitize", "", false, false, false, ""},
    {"sanitizer-options", "[A-Z]+SAN_OPTIONS", "", false, false, false, ""},
    {"private-key", "-----BEGIN (?:[A-Z0-9]+ )*PRIVATE KEY(?: BLOCK)?-----|PuTTY-User-Key-File-\\d+:", "", true, false, false, ""},
    {"bearer-token", "\\b(?:Bearer|bearer|BEARER)\\s+(?P<token>[A-Za-z0-9._~+/-]{20,}=*)", "", true, true, false, ""},
    {"cloud-api-key",
     "\\b(?:AKIA|ASIA|ABIA|ACCA)[0-9A-Z]{16}\\b|\\bgh[pousr]_[A-Za-z0-9]{36,}|\\bgithub_pat_[A-Za-z0"
     "-9_]{22,}|\\bglpat-[A-Za-z0-9_-]{20,}|\\bxox[abposr]-[A-Za-z0-9-]{10,}|\\bnpm_[A-Za-z0-9]{36,"
     "}|\\bAIza[0-9A-Za-z_-]{35}|\\b[rs]k_live_[0-9A-Za-z]{24,}|\\bsk-(?:ant|proj)-[A-Za-z0-9_-]{20"
     ",}|AccountKey=[A-Za-z0-9+/]{40,}={0,2}",
     "", true, false, false, ""},
    {"password-assignment",
     "(?P<name1>(?:[Pp]ass(?:word|wd)|PASS(?:WORD|WD)))(?:\\[\\w*\\])?[\\\"']?\\s*(?:=>|:=|[:=])\\s*[\\\""
     "'](?P<value1>[^\\\"'\\s$<{%*.(][^\\\"'\\s]*)[\\\"']|#\\s*define\\s+(?P<name2>\\w*(?:[Pp]ass(?:word|wd"
     ")|PASS(?:WORD|WD)))\\s+\\\"(?P<value2>[^\\\"'\\s$<{%*.(][^\\\"'\\s]*)\\\"|^\\s*(?:export\\s+)?(?P<name3"
     ">[A-Z0-9_]*PASS(?:WORD|WD))=(?P<value3>[^\\\"'\\s$<{%*.(][^\\\"'\\s]*)\\s*$",
     "", true, false, true, ""},
};

static const char *const binary_suffixes[] = {".o", ".a", ".so", ".profdata", ".profraw"};
static const char marker[] = "THROWAWAY TEST KEY";

static bool contains(struct text value, const char *needle)
{
    size_t length = strlen(needle);
    for (size_t i = 0; i + length <= value.length; i++) {
        if (memcmp(value.bytes + i, needle, length) == 0) {
            return true;
        }
    }
    return false;
}

bool patterns_compile(struct arena *arena, struct pattern_set *set)
{
    set->count = sizeof specs / sizeof specs[0];
    set->regexes = arena_allocate(arena, set->count * sizeof *set->regexes);
    set->rests = arena_allocate(arena, set->count * sizeof *set->rests);
    bool compiled = true;
    for (size_t i = 0; i < set->count; i++) {
        compiled = regex_compile(arena, specs[i].source, &set->regexes[i]) && compiled;
        compiled = (specs[i].rest[0] == '\0' || regex_compile(arena, specs[i].rest, &set->rests[i])) && compiled;
    }
    return compiled;
}

const char *patterns_id(size_t index)
{
    return specs[index].name;
}

bool patterns_is_secret(size_t index)
{
    return specs[index].secret;
}

bool patterns_is_binary_name(struct text path)
{
    struct text name = text_after_last(path, '/');
    for (size_t i = 0; i < sizeof binary_suffixes / sizeof binary_suffixes[0]; i++) {
        if (text_ends_with(name, text_of(binary_suffixes[i]))) {
            return true;
        }
    }
    return false;
}

struct text patterns_latin1(struct arena *arena, struct text raw)
{
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add(&out, "", 0);
    for (size_t i = 0; i < raw.length; i++) {
        buffer_add_code_point(&out, (unsigned char)raw.bytes[i]);
    }
    return buffer_text(&out);
}

static bool is_identifier(struct text value)
{
    for (size_t i = 0; i < value.length; i++) {
        char letter = value.bytes[i];
        bool alpha = (letter >= 'a' && letter <= 'z') || (letter >= 'A' && letter <= 'Z') || letter == '_';
        if (!alpha && (i == 0 || letter < '0' || letter > '9')) {
            return false;
        }
    }
    return value.length > 0;
}

static bool same_folded(struct text left, struct text right)
{
    if (left.length != right.length) {
        return false;
    }
    for (size_t i = 0; i < left.length; i++) {
        char first = left.bytes[i] >= 'A' && left.bytes[i] <= 'Z' ? (char)(left.bytes[i] + 32) : left.bytes[i];
        char second = right.bytes[i] >= 'A' && right.bytes[i] <= 'Z' ? (char)(right.bytes[i] + 32) : right.bytes[i];
        if (first != second) {
            return false;
        }
    }
    return true;
}

static size_t name_start(struct text line, size_t start)
{
    while (start > 0) {
        size_t back = start - 1;
        while (back > 0 && ((unsigned char)line.bytes[back] & 0xC0) == 0x80) {
            back--;
        }
        size_t length = 1;
        unsigned long code_point = utf8_decode(line, back, &length);
        if (code_point != '_' && !unicode_is_alnum(code_point)) {
            break;
        }
        start = back;
    }
    return start;
}

static bool assigns_own_name(const struct regex *regex, const struct regex_found *found)
{
    static const char *const names[] = {"name1", "name2", "name3"};
    static const char *const values[] = {"value1", "value2", "value3"};
    struct text name = {NULL, 0};
    struct text value = {NULL, 0};
    size_t form = 0;
    while (form < 3 && !regex_group(regex, found, names[form], &name)) {
        form++;
    }
    if (form == 3 || !regex_group(regex, found, values[form], &value) || !is_identifier(value)) {
        return false;
    }
    struct text line = found->input;
    size_t end = (size_t)(name.bytes - line.bytes) + name.length;
    size_t start = name_start(line, (size_t)(name.bytes - line.bytes));
    struct text whole = {line.bytes + start, end - start};
    return same_folded(value, whole) || same_folded(value, text_after_last(whole, '_'));
}

static bool match_hits(const struct regex *regex, const struct pattern_spec *spec, const struct regex_found *found)
{
    if (spec->random) {
        struct text token;
        return regex_group(regex, found, "token", &token) && entropy_looks_random(token);
    }
    return !spec->skip_own_name || !assigns_own_name(regex, found);
}

static size_t line_end(struct text line, size_t from)
{
    const char *newline = from < line.length ? memchr(line.bytes + from, '\n', line.length - from) : NULL;
    return newline == NULL ? line.length : (size_t)(newline - line.bytes);
}

static bool split_hits(struct arena *arena, const struct regex *prefix, const struct regex *rest, struct text line)
{
    struct regex_found found = {line, 0, 0, NULL, NULL};
    while (found.end <= line.length && regex_search(arena, prefix, line, &found)) {
        size_t stop = line_end(line, found.end);
        struct regex_found after = {{line.bytes, stop}, found.end, found.end, NULL, NULL};
        if (regex_search(arena, rest, after.input, &after)) {
            return true;
        }
        found.end = stop + 1;
    }
    return false;
}

static bool pattern_hits(struct arena *arena, const struct regex *regex, const struct pattern_spec *spec, struct text line)
{
    size_t starts[16];
    size_t ends[16];
    struct regex_found found = {line, 0, 0, starts, ends};
    while (found.end <= line.length && regex_search(arena, regex, line, &found)) {
        if (match_hits(regex, spec, &found)) {
            return true;
        }
        regex_pass_empty_match(&found);
    }
    return false;
}

static bool spec_hits(struct arena *arena, const struct pattern_set *set, size_t index, struct text line)
{
    if (specs[index].rest[0] == '\0') {
        return pattern_hits(arena, &set->regexes[index], &specs[index], line);
    }
    return split_hits(arena, &set->regexes[index], &set->rests[index], line);
}

void patterns_matching(struct arena *arena, const struct pattern_set *set, const struct pattern_line *line, bool *hits)
{
    struct text name = text_after_last(line->path, '/');
    bool marked = contains(line->line, marker) || contains(line->above, marker);
    for (size_t i = 0; i < set->count; i++) {
        bool exempt = specs[i].exempt_suffix[0] != '\0' && text_ends_with(name, text_of(specs[i].exempt_suffix));
        hits[i] = !exempt && !(specs[i].secret && marked) && spec_hits(arena, set, i, line->line);
    }
}
