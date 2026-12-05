#include "structure_judge.h"

#include "buffer.h"
#include "clex.h"
#include "file_io.h"
#include "pyrepr.h"
#include "realpath.h"

struct header_walk {
    struct judge_context *context;
    struct text tree;
    struct text root;
};

static void refusal_findings(struct judge_context *context, struct json_value *label, struct json_value *relative, struct text bytes)
{
    struct clex_refusals refusals;
    clex_source_refusals(context->arena, bytes, &refusals);
    for (size_t i = 0; i < (refusals.open ? 1 : refusals.count); i++) {
        struct json_value *finding = judge_finding(context, "refused-source", SEVERITY_ERROR);
        json_put_literal(context->arena, finding, "module", label);
        json_put_literal(context->arena, finding, "file", relative);
        if (refusals.open) {
            struct buffer reason;
            buffer_start(&reason, context->arena);
            buffer_add_string(&reason, "line ");
            buffer_add_unsigned(&reason, refusals.open_line);
            buffer_add_string(&reason, ": a block comment that never ends");
            json_put_literal(context->arena, finding, "check", json_literal(context->arena, "lex"));
            json_put_literal(context->arena, finding, "reason", json_string(context->arena, buffer_text(&reason)));
            continue;
        }
        json_put_literal(context->arena, finding, "line", json_integer(context->arena, (long long)refusals.items[i].line));
        json_put_literal(context->arena, finding, "check", json_literal(context->arena, refusals.items[i].rule));
        json_put_literal(context->arena, finding, "reason", json_literal(context->arena, refusals.items[i].why));
    }
}

static bool outside(struct header_walk *walk, struct json_value *module, const struct json_value *name)
{
    struct json_value *label = NULL;
    if (!pyaccess_key(judge_access(walk->context), module, "label", &label)) {
        return false;
    }
    struct buffer message;
    buffer_start(&message, walk->context->arena);
    pystr_value(&message, label);
    buffer_add_string(&message, ": a header outside the tree: ");
    pyrepr_value(&message, name);
    return judge_internal_error(walk->context, buffer_text(&message));
}

static bool inside(const struct header_walk *walk, struct text path)
{
    return path.length > walk->root.length && text_compare((struct text){path.bytes, walk->root.length}, walk->root) == 0 &&
           path.bytes[walk->root.length] == '/';
}

static bool not_a_path(struct header_walk *walk, const struct json_value *relative)
{
    struct buffer message;
    buffer_start(&message, walk->context->arena);
    buffer_add_string(&message, "join() argument must be str, bytes, or os.PathLike object, not '");
    buffer_add_string(&message, json_type_name(relative));
    buffer_add_byte(&message, '\'');
    return failure_raise(walk->context->failure, "TypeError", buffer_text(&message));
}

static struct text joined(struct arena *arena, struct text tree, struct text relative)
{
    if (relative.length > 0 && relative.bytes[0] == '/') {
        return relative;
    }
    struct buffer out;
    buffer_start(&out, arena);
    buffer_add_text(&out, tree);
    buffer_add_string(&out, tree.length == 0 || tree.bytes[tree.length - 1] == '/' ? "" : "/");
    buffer_add_text(&out, relative);
    return buffer_text(&out);
}

static bool header(struct header_walk *walk, struct json_value *module, const struct json_value *pair)
{
    struct pyaccess access = judge_access(walk->context);
    struct json_value *name = NULL;
    struct json_value *relative = NULL;
    struct json_value *label = NULL;
    struct text path;
    struct text bytes;
    if (!pyaccess_pair(access, pair, &name, &relative) || (relative->kind != JSON_STRING && !not_a_path(walk, relative)) ||
        !python_realpath(walk->context->arena, joined(walk->context->arena, walk->tree, relative->string), &path, walk->context->failure)) {
        return false;
    }
    if (!inside(walk, path)) {
        return outside(walk, module, name);
    }
    const char *zero = arena_copy(walk->context->arena, path.bytes, path.length);
    if (!pyaccess_key(access, module, "label", &label) || !file_read(walk->context->arena, zero, &bytes, walk->context->failure)) {
        return false;
    }
    refusal_findings(walk->context, label, relative, bytes);
    return true;
}

static bool module_headers(struct header_walk *walk, struct json_value *module)
{
    struct pyaccess access = judge_access(walk->context);
    struct json_value *headers = NULL;
    const struct json_value *items = NULL;
    if (!pyaccess_key(access, module, "headers", &headers) || !pyaccess_items(access, headers, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        if (!header(walk, module, items->items[i])) {
            return false;
        }
    }
    return true;
}

bool structure_header_findings(struct judge_context *context, const struct json_value *plan)
{
    const char *tree = NULL;
    struct json_value *modules = NULL;
    const struct json_value *items = NULL;
    struct header_walk walk = {context, {"", 0}, {"", 0}};
    if (!judge_path(context, "tree", &tree) || !pyaccess_key(judge_access(context), plan, "header_only", &modules)) {
        return false;
    }
    walk.tree = text_of(tree);
    if (!python_realpath(context->arena, walk.tree, &walk.root, context->failure) ||
        !pyaccess_items(judge_access(context), modules, &items)) {
        return false;
    }
    for (size_t i = 0; i < items->count; i++) {
        if (!module_headers(&walk, items->items[i])) {
            return false;
        }
    }
    return true;
}
