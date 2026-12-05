#include "sites.h"

struct site site_of_point(struct unit_files *files, const struct point *point)
{
    struct site site = {text_of(""), point->line};
    if (point->file == NULL) {
        work_fail_literal(files->work, "TypeError", "cannot unpack non-iterable NoneType object");
        return site;
    }
    site.file = unit_files_show(files, point->file);
    if (point->line == NO_LINE) {
        work_fail_literal(files->work, "TypeError", "a place without a line");
    }
    return site;
}

struct site site_of(struct unit_files *files, const struct node *node)
{
    struct site unknown = {text_of("unknown"), 0};
    if (node->begin.present && node->begin.expansion.file != NULL) {
        return site_of_point(files, &node->begin.expansion);
    }
    if (node->kind == KIND_CALL) {
        work_fail_literal(files->work, "ScanError", "a call without a location");
    }
    return unknown;
}

struct json_value *site_json(struct arena *arena, const struct site *site)
{
    struct json_value *object = json_new(arena, JSON_OBJECT);
    json_put_literal(arena, object, "file", json_string(arena, site->file));
    json_put_literal(arena, object, "line", line_json(arena, site->line));
    return object;
}

void site_key(struct row_key *key, struct arena *arena, const struct site *site)
{
    row_key_start(key, arena);
    row_key_text(key, site->file);
    row_key_line(key, site->line);
}

void add_word_fact(struct fact_rows *facts, const struct site *site, const char *field, const char *word)
{
    struct row_key key;
    struct json_value *fact = site_json(facts->arena, site);
    json_put_literal(facts->arena, fact, field, json_literal(facts->arena, word));
    site_key(&key, facts->arena, site);
    row_key_text(&key, text_of(word));
    row_key_order_ends(&key);
    fact_rows_add(facts, &key, fact);
}
