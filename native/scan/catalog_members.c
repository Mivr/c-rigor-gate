#include "catalog.h"

struct word_rule {
    const char *word;
    const char *rule;
};

static const struct word_rule word_rules[] = {
    {"float", "floating"},     {"double", "floating"},     {"_Complex", "floating"},     {"_Imaginary", "floating"}, {"union", "union"},
    {"enum", "nested-type"},   {"const", "qualifier"},     {"volatile", "qualifier"},    {"_Atomic", "qualifier"},   {"restrict", "qualifier"},
    {"static", "qualifier"},   {"register", "qualifier"},  {"extern", "qualifier"},      {"_Thread_local", "qualifier"},
};

enum { SIZE_LIMIT = 65536 };

struct body {
    struct catalog_scan *scan;
    size_t unit;
    const struct catalog_source *source;
    struct catalog_shape *shape;
    struct text prefix;
    size_t offset;
};

struct member {
    struct catalog_span declarators;
    enum catalog_scalar scalar;
    const struct catalog_shape *nested;
};

static const char *word_problem(const struct catalog_source *source, size_t index)
{
    for (size_t i = 0; i < sizeof word_rules / sizeof word_rules[0]; i++) {
        if (catalog_token_is(source, index, word_rules[i].word)) {
            return word_rules[i].rule;
        }
    }
    return catalog_is_attribute(source, index) ? "attribute" : NULL;
}

static const char *span_problem(const struct catalog_source *source, struct catalog_span span, struct text *word)
{
    size_t index = span.start;
    while (index < span.end) {
        const char *problem = word_problem(source, index);
        bool mark = catalog_token_is(source, index, "*") || catalog_token_is(source, index, ":");
        problem = problem == NULL && mark ? (catalog_token_is(source, index, "*") ? "pointer" : "bit-field") : problem;
        if (problem != NULL) {
            *word = source->tokens[index].text;
            return problem;
        }
        bool skips = catalog_token_is(source, index, "[") || catalog_token_is(source, index, "{");
        index = skips ? catalog_matching(source, index) + 1 : index + 1;
    }
    return NULL;
}

static struct text path_of(struct body *body, struct text name)
{
    return body->prefix.length == 0 ? name : text_concat(body->scan->work.arena, text_concat(body->scan->work.arena, body->prefix, text_of(".")), name);
}

static void problem(struct body *body, const char *rule, struct text name, struct text detail)
{
    catalog_finding(body->scan, rule, path_of(body, name), detail);
    body->shape->readable = false;
}

static size_t place(struct body *body, struct text name, size_t alignment, size_t size)
{
    if (body->offset % alignment != 0) {
        problem(body, "implicit-padding", name, text_of(""));
        body->offset += alignment - body->offset % alignment;
    }
    size_t start = body->offset;
    body->offset += size;
    body->shape->alignment = alignment > body->shape->alignment ? alignment : body->shape->alignment;
    return start;
}

static void add_leaf(struct body *body, struct catalog_leaf leaf)
{
    struct catalog_leaf *added = list_add(body->scan->work.arena, &body->shape->leaves, sizeof *added);
    *added = leaf;
}

static void place_member(struct body *body, const struct member *member, struct text name, size_t count)
{
    if (member->nested == NULL) {
        size_t bytes = catalog_scalar_bytes(member->scalar);
        size_t start = place(body, name, bytes, bytes * count);
        add_leaf(body, (struct catalog_leaf){path_of(body, name), member->scalar, count, start});
        return;
    }
    const struct catalog_shape *nested = member->nested;
    size_t start = place(body, name, nested->alignment, nested->size);
    const struct catalog_leaf *leaves = nested->leaves.items;
    for (size_t i = 0; i < nested->leaves.count; i++) {
        struct text path = text_concat(body->scan->work.arena, text_concat(body->scan->work.arena, path_of(body, name), text_of(".")), leaves[i].path);
        add_leaf(body, (struct catalog_leaf){path, leaves[i].scalar, leaves[i].count, start + leaves[i].offset});
    }
}

static bool dimension(struct body *body, struct catalog_span span, struct text name, size_t *count)
{
    struct catalog_number number;
    bool read = span.end > span.start && catalog_evaluate((struct catalog_place){body->scan, body->unit, span}, &number);
    if (!read || number.negative || number.magnitude == 0 || number.magnitude > SIZE_LIMIT) {
        problem(body, "array-size", name, catalog_span_text(body->scan->work.arena, body->source, span));
        return false;
    }
    *count = (size_t)number.magnitude;
    return true;
}

static bool declarator_formed(struct body *body, struct catalog_span span, struct text name, size_t close)
{
    const struct catalog_source *source = body->source;
    if (name.length == 0 || (close == span.start && span.end != span.start + 1) || (close > span.start && close + 1 != span.end)) {
        problem(body, close + 1 < span.end && catalog_token_is(source, close + 1, "[") ? "array-size" : "declarator-form", name, text_of(""));
        return false;
    }
    return true;
}

static void read_declarator(struct body *body, const struct member *member, struct catalog_span span)
{
    const struct catalog_source *source = body->source;
    struct text name = catalog_token_kind_is(source, span.start, CATALOG_NAME) ? source->tokens[span.start].text : text_of("");
    size_t count = 1;
    size_t close = catalog_token_is(source, span.start + 1, "[") ? catalog_matching(source, span.start + 1) : span.start;
    if (!declarator_formed(body, span, name, close)) {
        return;
    }
    if (close > span.start && !dimension(body, (struct catalog_span){span.start + 2, close}, name, &count)) {
        return;
    }
    if (member->nested != NULL && count > 1) {
        problem(body, "struct-array", name, text_of(""));
        return;
    }
    place_member(body, member, name, count);
}

static bool is_type_name(const struct catalog_source *source, size_t start)
{
    return catalog_token_kind_is(source, start, CATALOG_NAME) && !catalog_token_is(source, start, "struct");
}

static bool member_type(struct body *body, size_t start, struct member *member)
{
    const struct catalog_source *source = body->source;
    struct text word = source->tokens[start].text;
    bool tagged = catalog_token_is(source, start, "struct") && catalog_token_kind_is(source, start + 1, CATALOG_NAME);
    struct catalog_span type = {start, tagged ? start + 2 : start + 1};
    member->scalar = tagged ? SCALAR_NONE : catalog_scalar_of_type(word);
    member->nested = NULL;
    member->declarators.start = type.end;
    if (member->scalar != SCALAR_NONE) {
        return true;
    }
    bool named = tagged || is_type_name(source, start);
    member->nested = named ? catalog_shape_of(body->scan, body->unit, type) : NULL;
    if (member->nested == NULL) {
        problem(body, named && !tagged ? "not-fixed-width" : "declarator-form", text_of(""), word);
    }
    return member->nested != NULL;
}

static bool inline_type(struct body *body, size_t start, struct member *member)
{
    const struct catalog_source *source = body->source;
    size_t close = catalog_matching(source, start + 1);
    struct catalog_shape *inner = arena_allocate(body->scan->work.arena, sizeof *inner);
    *inner = (struct catalog_shape){body->shape->type, body->unit, 0, 1, {NULL, 0, 0}, true, false};
    struct catalog_layout layout = {{NULL, 0}, start, start + 2, close, false, false, true, false};
    catalog_shape_read(body->scan, inner, &layout);
    member->scalar = SCALAR_NONE;
    member->nested = inner->readable ? inner : NULL;
    member->declarators.start = close + 1;
    body->shape->readable = body->shape->readable && inner->readable;
    return member->nested != NULL;
}

static void read_declarators(struct body *body, const struct member *member, size_t end, struct text word)
{
    struct list parts = {NULL, 0, 0};
    catalog_split_list(body->scan->work.arena, body->source, (struct catalog_span){member->declarators.start, end}, &parts);
    const struct catalog_span *spans = parts.items;
    for (size_t i = 0; i < parts.count; i++) {
        read_declarator(body, member, spans[i]);
    }
    if (parts.count == 0) {
        problem(body, "declarator-form", text_of(""), word);
    }
}

static void read_member(struct body *body, struct catalog_span span)
{
    const struct catalog_source *source = body->source;
    struct member member;
    struct text word = {"", 0};
    const char *found = span_problem(source, span, &word);
    bool assertion = catalog_token_is(source, span.start, "_Static_assert") || catalog_token_is(source, span.start, "static_assert");
    if (assertion || span.start == span.end) {
        return;
    }
    if (found != NULL) {
        problem(body, found, text_of(""), word);
        return;
    }
    bool inline_struct = catalog_token_is(source, span.start, "struct") && catalog_token_is(source, span.start + 1, "{");
    if (!(inline_struct ? inline_type(body, span.start, &member) : member_type(body, span.start, &member))) {
        return;
    }
    read_declarators(body, &member, span.end, word);
}

static void finish(struct body *body)
{
    struct catalog_shape *shape = body->shape;
    if (shape->leaves.count == 0) {
        problem(body, "empty-struct", text_of(""), shape->type);
    }
    if (body->offset % shape->alignment != 0) {
        problem(body, "implicit-padding", text_of(""), text_of("end"));
    }
    if (body->offset > SIZE_LIMIT) {
        problem(body, "too-large", text_of(""), shape->type);
    }
    shape->size = body->offset;
}

void catalog_shape_read(struct catalog_scan *scan, struct catalog_shape *shape, const struct catalog_layout *layout)
{
    const struct catalog_source *source = &scan->units[shape->unit].source;
    struct body body = {scan, shape->unit, source, shape, {"", 0}, 0};
    shape->readable = true;
    shape->alignment = 1;
    if (layout->is_union || layout->has_attribute) {
        problem(&body, layout->is_union ? "union" : "attribute", text_of(""), layout->name);
        return;
    }
    struct list parts = {NULL, 0, 0};
    catalog_split_members(scan->work.arena, source, (struct catalog_span){layout->body, layout->end}, &parts);
    const struct catalog_span *spans = parts.items;
    for (size_t i = 0; i < parts.count; i++) {
        read_member(&body, spans[i]);
    }
    finish(&body);
}
