#include "catalog_run.h"

#include "directory.h"
#include "file_io.h"
#include "repo_path.h"
#include "utf8.h"

struct lexer {
    struct text bytes;
    size_t place;
};

static bool is_name_byte(char byte)
{
    return (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') || (byte >= '0' && byte <= '9') || byte == '_';
}

static size_t skip_quoted(struct text bytes, size_t place)
{
    char quote = bytes.bytes[place++];
    while (place < bytes.length && bytes.bytes[place] != quote && bytes.bytes[place] != '\n') {
        place += bytes.bytes[place] == '\\' ? 2 : 1;
    }
    return place + 1;
}

static bool ends_comment(struct text bytes, size_t place, bool line)
{
    if (line) {
        return bytes.bytes[place] == '\n';
    }
    return bytes.bytes[place] == '*' && place + 1 < bytes.length && bytes.bytes[place + 1] == '/';
}

static size_t skip_comment(struct text bytes, size_t place)
{
    bool line = bytes.bytes[place + 1] == '/';
    place += 2;
    while (place < bytes.length && !ends_comment(bytes, place, line)) {
        place++;
    }
    return line ? place : place + 2;
}

static bool is_comment(struct text bytes, size_t place)
{
    return bytes.bytes[place] == '/' && place + 1 < bytes.length && (bytes.bytes[place + 1] == '/' || bytes.bytes[place + 1] == '*');
}

static bool is_token_start(char byte)
{
    return byte > ' ' && byte <= '~' && byte != '"' && byte != '\'';
}

static void skip_blanks(struct lexer *lexer)
{
    struct text bytes = lexer->bytes;
    while (lexer->place < bytes.length) {
        char byte = bytes.bytes[lexer->place];
        if (is_comment(bytes, lexer->place)) {
            lexer->place = skip_comment(bytes, lexer->place);
        } else if (byte == '"' || byte == '\'') {
            lexer->place = skip_quoted(bytes, lexer->place);
        } else if (is_token_start(byte)) {
            return;
        } else {
            lexer->place++;
        }
    }
}

static bool next_token(struct lexer *lexer, struct text *token)
{
    skip_blanks(lexer);
    if (lexer->place >= lexer->bytes.length) {
        return false;
    }
    size_t start = lexer->place++;
    while (is_name_byte(lexer->bytes.bytes[start]) && lexer->place < lexer->bytes.length && is_name_byte(lexer->bytes.bytes[lexer->place])) {
        lexer->place++;
    }
    *token = (struct text){lexer->bytes.bytes + start, lexer->place - start};
    return true;
}

static bool next_is(struct lexer *lexer, const char *wanted)
{
    struct text token;
    return next_token(lexer, &token) && text_is(token, wanted);
}

static bool next_is_name(struct lexer *lexer)
{
    struct text token;
    return next_token(lexer, &token) && is_name_byte(token.bytes[0]);
}

static bool skip_brackets(struct lexer *lexer)
{
    struct text token;
    size_t depth = 1;
    while (depth > 0 && next_token(lexer, &token)) {
        depth += text_is(token, "[") ? 1 : 0;
        depth -= text_is(token, "]") ? 1 : 0;
    }
    return depth == 0;
}

static bool has_descriptor(struct text bytes)
{
    struct lexer lexer = {bytes, 0};
    struct text token;
    while (next_token(&lexer, &token)) {
        if (!text_is(token, "catalog_entry")) {
            continue;
        }
        struct lexer after = lexer;
        if (next_is_name(&after) && next_is(&after, "[") && skip_brackets(&after) && next_is(&after, "=") && next_is(&after, "{")) {
            return true;
        }
    }
    return false;
}

static bool is_listed(const struct catalog_list *list, struct text path)
{
    for (size_t i = 0; i < list->count; i++) {
        if (text_equal(list->items[i].header, path)) {
            return true;
        }
    }
    return false;
}

static bool is_source(const struct git_tree_entry *entry)
{
    struct utf8_problem problem;
    bool plain = json_is_string(entry->mode, "100644") || json_is_string(entry->mode, "100755");
    bool source = text_ends_with(entry->path, text_of(".h")) || text_ends_with(entry->path, text_of(".c"));
    return plain && source && !utf8_find_problem(entry->path, &problem) && repo_path_unsafe_reason(entry->path) == NULL;
}

static bool check_file(struct catalog_run *run, const struct git_tree_entry *entry)
{
    struct arena *arena = run->context->arena;
    struct text bytes;
    const char *path = directory_join(arena, run->tree, entry->path);
    if (path_is_link(path)) {
        return true;
    }
    if (!file_read(arena, path, &bytes, run->context->failure)) {
        return false;
    }
    if (has_descriptor(bytes)) {
        struct json_value *finding = judge_finding(run->context, "catalog-unlisted", SEVERITY_ERROR);
        json_put_literal(arena, finding, "path", json_string(arena, entry->path));
    }
    return true;
}

bool catalog_unlisted(struct catalog_run *run)
{
    for (size_t i = 0; i < run->facts.tree_count; i++) {
        const struct git_tree_entry *entry = &run->facts.tree[i];
        if (is_source(entry) && !is_listed(&run->list, entry->path) && !check_file(run, entry)) {
            return false;
        }
    }
    return true;
}
