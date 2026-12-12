#include "gen_walk.h"

#include "pyrepr.h"
#include "tool_error.h"
#include "walker.h"

static bool is_blank(struct text data)
{
    for (size_t i = 0; i < data.length; i++) {
        if (data.bytes[i] != ' ' && (data.bytes[i] < '\t' || data.bytes[i] > '\r')) {
            return false;
        }
    }
    return true;
}

static bool refuse_blind(struct work work, struct text main)
{
    struct buffer message;
    buffer_start(&message, work.arena);
    buffer_add_string(&message, "gen.py: no location in the AST names ");
    pyrepr_text(&message, main);
    buffer_add_string(&message, "; the generator would be blind");
    return tool_exit(work, &message);
}

bool gen_walk(struct generator *generator, const struct json_value *ast)
{
    struct work work = generator->work;
    struct text data = generator->source.data;
    struct ast_reader reader = {.work = work, .main = generator->main, .data = data, .file = {"", 0}};
    struct ast_node root;
    if (ast->kind == JSON_OBJECT || is_blank(data)) {
        ast_node_read(&reader, ast, &root);
    }
    if (work.failure->raised || (!reader.main_seen && !is_blank(data))) {
        return !work.failure->raised && refuse_blind(work, generator->main);
    }
    source_open(work.arena, data, &generator->source);
    generator->hidden_seen = json_new(work.arena, JSON_OBJECT);
    generator->known_system = json_new(work.arena, JSON_OBJECT);
    generator->header_seen = json_new(work.arena, JSON_OBJECT);
    declared_read(work, &root, &generator->declared);
    walker_visit_all(generator, &root);
    return !work.failure->raised && accounting_check(work, ast, generator->system_roots, &generator->claimed);
}
