#include "regex_node.h"

#include "buffer.h"
#include "utf8.h"

#include <stdint.h>
#include <string.h>

enum { REGEX_CAPACITY = 32, OPEN_BRACE = 0x7B, CLOSE_BRACE = 0x7D };

struct regex_parser {
    struct arena *arena;
    struct text pattern;
    size_t offset;
    bool broken;
    struct buffer names;
    size_t groups;
};

static struct regex_node *parse_choice(struct regex_parser *parser);

static struct regex_node *new_node(struct regex_parser *parser, enum regex_kind kind)
{
    struct regex_node *node = arena_allocate(parser->arena, sizeof *node);
    memset(node, 0, sizeof *node);
    node->kind = kind;
    return node;
}

static char peek(const struct regex_parser *parser)
{
    return parser->offset < parser->pattern.length ? parser->pattern.bytes[parser->offset] : '\0';
}

static bool accept(struct regex_parser *parser, char wanted)
{
    if (peek(parser) != wanted || parser->offset >= parser->pattern.length) {
        return false;
    }
    parser->offset++;
    return true;
}

static void add_child(struct regex_parser *parser, struct regex_node *node, struct regex_node *child)
{
    if (node->child_count == node->child_capacity) {
        size_t capacity = node->child_capacity == 0 ? 8 : node->child_capacity * 2;
        struct regex_node **children = arena_allocate(parser->arena, capacity * sizeof *children);
        if (node->child_count > 0) {
            memcpy(children, node->children, node->child_count * sizeof *children);
        }
        node->children = children;
        node->child_capacity = capacity;
    }
    node->children[node->child_count++] = child;
}

static void add_range(struct regex_parser *parser, struct regex_node *node, unsigned long low, unsigned long high)
{
    if (node->range_count == REGEX_CAPACITY || low > high) {
        parser->broken = true;
        return;
    }
    if (node->ranges == NULL) {
        node->ranges = arena_allocate(parser->arena, REGEX_CAPACITY * sizeof *node->ranges);
    }
    node->ranges[node->range_count].low = low;
    node->ranges[node->range_count].high = high;
    node->range_count++;
}

static unsigned long next_code_point(struct regex_parser *parser)
{
    if (parser->offset >= parser->pattern.length) {
        parser->broken = true;
        return 0;
    }
    size_t length = 1;
    unsigned long code_point = utf8_decode(parser->pattern, parser->offset, &length);
    parser->offset += length;
    return code_point;
}

static unsigned long escaped_code_point(struct regex_parser *parser)
{
    unsigned long code_point = next_code_point(parser);
    bool letter = (code_point >= 'a' && code_point <= 'z') || (code_point >= 'A' && code_point <= 'Z');
    bool digit = code_point >= '0' && code_point <= '9';
    if (code_point == 'n') {
        return '\n';
    }
    if (code_point == 't') {
        return '\t';
    }
    parser->broken = parser->broken || letter || digit;
    return code_point;
}

static unsigned category_of(unsigned long letter)
{
    static const char letters[] = "wsdWSD";
    static const unsigned categories[] = {REGEX_WORD, REGEX_SPACE, REGEX_DIGIT};
    const char *found = letter < 0x80 && letter != 0 ? strchr(letters, (int)letter) : NULL;
    return found == NULL ? 0 : categories[(found - letters) % 3];
}

static bool category_negated(unsigned long letter)
{
    return letter == 'W' || letter == 'S' || letter == 'D';
}

static void parse_member(struct regex_parser *parser, struct regex_node *node)
{
    unsigned long low = next_code_point(parser);
    if (low == '\\' && category_of((unsigned char)peek(parser)) != 0) {
        unsigned long letter = next_code_point(parser);
        parser->broken = parser->broken || category_negated(letter);
        node->categories |= category_of(letter);
        return;
    }
    low = low == '\\' ? escaped_code_point(parser) : low;
    bool range = peek(parser) == '-' && parser->offset + 1 < parser->pattern.length && parser->pattern.bytes[parser->offset + 1] != ']';
    unsigned long high = low;
    if (range) {
        parser->offset++;
        high = next_code_point(parser);
        high = high == '\\' ? escaped_code_point(parser) : high;
    }
    add_range(parser, node, low, high);
}

static struct regex_node *parse_class(struct regex_parser *parser)
{
    struct regex_node *node = new_node(parser, REGEX_CLASS);
    node->negated = accept(parser, '^');
    bool first = true;
    while (!parser->broken && (first || peek(parser) != ']')) {
        first = false;
        parse_member(parser, node);
    }
    parser->broken = parser->broken || !accept(parser, ']');
    return node;
}

static struct regex_node *single(struct regex_parser *parser, unsigned long code_point, bool negated)
{
    struct regex_node *node = new_node(parser, REGEX_CLASS);
    node->negated = negated;
    add_range(parser, node, code_point, code_point);
    return node;
}

static struct regex_node *wrap_group(struct regex_parser *parser, enum regex_kind kind, size_t group)
{
    struct regex_node *node = new_node(parser, kind);
    node->group = group;
    struct regex_node *child = parse_choice(parser);
    if (kind == REGEX_BEHIND && child->kind == REGEX_SEQUENCE && child->child_count == 1) {
        child = child->children[0];
    }
    add_child(parser, node, child);
    bool single = kind != REGEX_BEHIND || child->kind == REGEX_CLASS;
    parser->broken = parser->broken || !accept(parser, ')') || !single;
    return node;
}

static struct regex_node *named_group(struct regex_parser *parser)
{
    size_t start = parser->offset;
    while (parser->offset < parser->pattern.length && peek(parser) != '>') {
        parser->offset++;
    }
    const char *name = arena_copy(parser->arena, parser->pattern.bytes + start, parser->offset - start);
    parser->broken = parser->broken || !accept(parser, '>');
    buffer_add(&parser->names, (const char *)&name, sizeof name);
    return wrap_group(parser, REGEX_GROUP, parser->groups++);
}

static struct regex_node *parse_group(struct regex_parser *parser)
{
    if (!accept(parser, '?')) {
        const char *name = NULL;
        buffer_add(&parser->names, (const char *)&name, sizeof name);
        return wrap_group(parser, REGEX_GROUP, parser->groups++);
    }
    if (accept(parser, 'P') && accept(parser, '<')) {
        return named_group(parser);
    }
    if (accept(parser, '<') && accept(parser, '!')) {
        return wrap_group(parser, REGEX_BEHIND, 0);
    }
    parser->broken = parser->broken || !accept(parser, ':');
    struct regex_node *node = parse_choice(parser);
    parser->broken = parser->broken || !accept(parser, ')');
    return node;
}

static struct regex_node *escaped_atom(struct regex_parser *parser)
{
    unsigned long letter = (unsigned char)peek(parser);
    if (category_of(letter) != 0) {
        struct regex_node *node = new_node(parser, REGEX_CLASS);
        parser->offset++;
        node->categories = category_of(letter);
        node->negated = category_negated(letter);
        return node;
    }
    if (letter == 'b' || letter == 'B') {
        struct regex_node *node = new_node(parser, REGEX_BOUNDARY);
        parser->offset++;
        node->negated = letter == 'B';
        return node;
    }
    return single(parser, escaped_code_point(parser), false);
}

static bool is_quantifier(unsigned long code_point)
{
    return code_point == '*' || code_point == '+' || code_point == '?' || code_point == OPEN_BRACE;
}

static struct regex_node *parse_atom(struct regex_parser *parser)
{
    unsigned long code_point = next_code_point(parser);
    if (code_point == '(') {
        return parse_group(parser);
    }
    if (code_point == '[') {
        return parse_class(parser);
    }
    if (code_point == '$' || code_point == '^') {
        return new_node(parser, code_point == '$' ? REGEX_END : REGEX_START);
    }
    if (code_point == '.' || code_point == '\\') {
        return code_point == '.' ? single(parser, '\n', true) : escaped_atom(parser);
    }
    parser->broken = parser->broken || is_quantifier(code_point);
    return single(parser, code_point, false);
}

static size_t parse_number(struct regex_parser *parser, size_t absent)
{
    size_t value = 0;
    bool seen = false;
    while (peek(parser) >= '0' && peek(parser) <= '9') {
        value = value * 10 + (size_t)(peek(parser) - '0');
        parser->offset++;
        seen = true;
    }
    return seen ? value : absent;
}

static void parse_bounds(struct regex_parser *parser, struct regex_node *node)
{
    node->minimum = parse_number(parser, SIZE_MAX);
    node->maximum = accept(parser, ',') ? parse_number(parser, SIZE_MAX) : node->minimum;
    parser->broken = parser->broken || node->minimum == SIZE_MAX || node->minimum > node->maximum || !accept(parser, CLOSE_BRACE);
}

static bool has_capture(const struct regex_node *node)
{
    bool found = node->kind == REGEX_GROUP;
    for (size_t i = 0; i < node->child_count && !found; i++) {
        found = has_capture(node->children[i]);
    }
    return found;
}

static bool repeatable(const struct regex_node *atom, const struct regex_node *repeat)
{
    if (atom->kind == REGEX_CLASS) {
        return true;
    }
    bool assertion = atom->kind == REGEX_END || atom->kind == REGEX_START || atom->kind == REGEX_BOUNDARY || atom->kind == REGEX_BEHIND;
    return !assertion && (repeat->maximum <= 1 || !has_capture(atom));
}

static struct regex_node *parse_repeat(struct regex_parser *parser)
{
    struct regex_node *atom = parse_atom(parser);
    char quantifier = peek(parser);
    if (quantifier != '*' && quantifier != '+' && quantifier != '?' && quantifier != OPEN_BRACE) {
        return atom;
    }
    parser->offset++;
    struct regex_node *node = new_node(parser, REGEX_REPEAT);
    add_child(parser, node, atom);
    node->minimum = quantifier == '+' ? 1 : 0;
    node->maximum = quantifier == '?' ? 1 : SIZE_MAX;
    if (quantifier == OPEN_BRACE) {
        parse_bounds(parser, node);
    }
    node->lazy = accept(parser, '?');
    parser->broken = parser->broken || !repeatable(atom, node);
    return node;
}

static struct regex_node *parse_sequence(struct regex_parser *parser)
{
    struct regex_node *node = new_node(parser, REGEX_SEQUENCE);
    while (!parser->broken && parser->offset < parser->pattern.length && peek(parser) != '|' && peek(parser) != ')') {
        add_child(parser, node, parse_repeat(parser));
    }
    return node;
}

static struct regex_node *parse_choice(struct regex_parser *parser)
{
    struct regex_node *node = new_node(parser, REGEX_CHOICE);
    add_child(parser, node, parse_sequence(parser));
    while (!parser->broken && accept(parser, '|')) {
        add_child(parser, node, parse_sequence(parser));
    }
    return node->child_count == 1 ? node->children[0] : node;
}

static void first_of(const struct regex_node *node, struct regex_first *set);

static void merge_first(struct regex_first *into, const struct regex_first *part)
{
    for (size_t i = 0; i < sizeof into->bits; i++) {
        into->bits[i] |= part->bits[i];
    }
    into->other = into->other || part->other;
}

static void class_first(const struct regex_node *node, struct regex_first *set)
{
    bool wide = node->negated || node->categories != 0;
    for (unsigned long code_point = 0; code_point < 256; code_point++) {
        unsigned char bit = (unsigned char)(regex_class_has(node, code_point) ? 1u << (code_point % 8) : 0);
        set->bits[code_point / 8] |= bit;
    }
    for (size_t i = 0; i < node->range_count; i++) {
        wide = wide || node->ranges[i].high >= 256;
    }
    set->other = set->other || wide;
    set->nullable = false;
}

static void children_first(const struct regex_node *node, struct regex_first *set, bool sequence)
{
    bool nullable = sequence;
    for (size_t i = 0; i < node->child_count; i++) {
        struct regex_first part;
        memset(&part, 0, sizeof part);
        first_of(node->children[i], &part);
        merge_first(set, &part);
        nullable = sequence ? part.nullable : nullable || part.nullable;
        if (sequence && !part.nullable) {
            break;
        }
    }
    set->nullable = nullable;
}

static void first_of(const struct regex_node *node, struct regex_first *set)
{
    if (node->kind == REGEX_CLASS) {
        class_first(node, set);
    } else if (node->kind == REGEX_SEQUENCE || node->kind == REGEX_CHOICE) {
        children_first(node, set, node->kind == REGEX_SEQUENCE);
    } else if (node->kind == REGEX_REPEAT || node->kind == REGEX_GROUP) {
        children_first(node, set, true);
        set->nullable = set->nullable || (node->kind == REGEX_REPEAT && node->minimum == 0);
    } else {
        set->nullable = true;
    }
}

static const struct regex_first *known_first(struct arena *arena, const struct regex_first *set)
{
    if (set->nullable) {
        return NULL;
    }
    struct regex_first *kept = arena_allocate(arena, sizeof *kept);
    *kept = *set;
    return kept;
}

static void link_after(struct arena *arena, const struct regex_node *sequence)
{
    struct regex_first rest;
    memset(&rest, 0, sizeof rest);
    rest.nullable = true;
    for (size_t i = sequence->child_count; i > 0; i--) {
        struct regex_first part;
        memset(&part, 0, sizeof part);
        sequence->children[i - 1]->after = known_first(arena, &rest);
        first_of(sequence->children[i - 1], &part);
        if (part.nullable) {
            merge_first(&part, &rest);
            part.nullable = rest.nullable;
        }
        rest = part;
    }
}

static void set_first(struct arena *arena, struct regex_node *node)
{
    struct regex_first set;
    memset(&set, 0, sizeof set);
    first_of(node, &set);
    node->first = known_first(arena, &set);
}

static void link_first(struct arena *arena, struct regex_node *node)
{
    if (node->kind == REGEX_SEQUENCE) {
        link_after(arena, node);
    }
    for (size_t i = 0; i < node->child_count; i++) {
        if (node->kind == REGEX_CHOICE || node->children[i]->kind == REGEX_CLASS) {
            set_first(arena, node->children[i]);
        }
        link_first(arena, node->children[i]);
    }
}

bool regex_compile(struct arena *arena, const char *pattern, struct regex *regex)
{
    struct regex_parser parser = {arena, text_of(pattern), 0, false, {NULL, NULL, 0, 0}, 0};
    buffer_start(&parser.names, arena);
    struct regex_node *root = parse_choice(&parser);
    if (!parser.broken) {
        set_first(arena, root);
        link_first(arena, root);
    }
    regex->root = root;
    regex->first = root->first;
    regex->group_count = parser.groups;
    regex->group_names = (const char *const *)(const void *)parser.names.bytes;
    return !parser.broken && parser.offset == parser.pattern.length;
}

