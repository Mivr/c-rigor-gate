#include "catalog.h"

static const char *const attribute_words[] = {"__attribute__", "__attribute", "__declspec", "_Alignas", "alignas", "__packed"};

bool catalog_is_attribute(const struct catalog_source *source, size_t index)
{
    if (catalog_token_is(source, index, "[") && catalog_token_is(source, index + 1, "[")) {
        return true;
    }
    for (size_t i = 0; i < sizeof attribute_words / sizeof attribute_words[0]; i++) {
        if (catalog_token_is(source, index, attribute_words[i])) {
            return true;
        }
    }
    return false;
}

static size_t skip_attributes(const struct catalog_source *source, size_t index, bool *found)
{
    while (catalog_is_attribute(source, index)) {
        *found = true;
        bool bracket = catalog_token_is(source, index, "[");
        size_t open = bracket ? index : index + 1;
        index = bracket || catalog_token_is(source, open, "(") ? catalog_matching(source, open) + 1 : index + 1;
    }
    return index;
}

static void add_layout(struct catalog_scan *scan, struct text name, struct catalog_layout shape)
{
    struct catalog_layout *layout = list_add(scan->work.arena, &scan->layouts, sizeof *layout);
    *layout = shape;
    layout->name = name;
}

static size_t add_typedef_names(struct catalog_scan *scan, size_t index, struct catalog_layout shape)
{
    const struct catalog_source *source = &scan->source;
    while (catalog_token_kind_is(source, index, CATALOG_NAME)) {
        add_layout(scan, source->tokens[index].text, shape);
        index++;
        if (!catalog_token_is(source, index, ",") || !catalog_token_kind_is(source, index + 1, CATALOG_NAME)) {
            return index;
        }
        index++;
    }
    return index;
}

static size_t struct_at(struct catalog_scan *scan, size_t index, bool typedef_seen)
{
    const struct catalog_source *source = &scan->source;
    struct catalog_layout shape = {{NULL, 0}, index, 0, 0, false, catalog_token_is(source, index, "union"), !scan->inner_walk, false};
    size_t place = skip_attributes(source, index + 1, &shape.has_attribute);
    struct text tag = {NULL, 0};
    if (catalog_token_kind_is(source, place, CATALOG_NAME)) {
        tag = source->tokens[place].text;
        place = skip_attributes(source, place + 1, &shape.has_attribute);
    }
    if (!catalog_token_is(source, place, "{")) {
        return place;
    }
    shape.body = place + 1;
    shape.end = catalog_matching(source, place);
    place = skip_attributes(source, shape.end + 1, &shape.has_attribute);
    if (tag.length > 0) {
        struct catalog_layout tagged = shape;
        tagged.is_tag = true;
        add_layout(scan, tag, tagged);
    }
    return typedef_seen ? add_typedef_names(scan, place, shape) : place;
}

struct walk_state {
    bool typedef_seen;
    bool initializer;
};

static bool is_declarator_end(const struct catalog_source *source, size_t index)
{
    static const char *const words[] = {"__asm__", "__asm", "asm"};
    if (!catalog_token_kind_is(source, index, CATALOG_NAME) || catalog_is_attribute(source, index)) {
        return true;
    }
    for (size_t i = 0; i < sizeof words / sizeof words[0]; i++) {
        if (catalog_token_is(source, index, words[i])) {
            return true;
        }
    }
    return false;
}

static size_t parameters_end(const struct catalog_source *source, size_t open, const struct walk_state *state)
{
    size_t close = catalog_matching(source, open);
    bool function = open > 0 && catalog_token_kind_is(source, open - 1, CATALOG_NAME) && !state->initializer;
    if (!function || is_declarator_end(source, close + 1)) {
        return close + 1;
    }
    size_t index = close + 1;
    while (index < source->count && !catalog_token_is(source, index, "{")) {
        bool opens = catalog_token_is(source, index, "(") || catalog_token_is(source, index, "[");
        index = opens ? catalog_matching(source, index) + 1 : index + 1;
    }
    return index < source->count ? catalog_matching(source, index) + 1 : index;
}

static size_t top_level_step(struct catalog_scan *scan, size_t index, struct walk_state *state)
{
    const struct catalog_source *source = &scan->source;
    if (catalog_token_is(source, index, "typedef") || catalog_token_is(source, index, ";")) {
        state->typedef_seen = catalog_token_is(source, index, "typedef");
        state->initializer = false;
        return index + 1;
    }
    state->initializer = state->initializer || catalog_token_is(source, index, "=");
    if (catalog_token_is(source, index, "struct") || catalog_token_is(source, index, "union")) {
        return struct_at(scan, index, state->typedef_seen);
    }
    if (catalog_token_is(source, index, "(")) {
        return parameters_end(source, index, state);
    }
    bool opens = catalog_token_is(source, index, "{") || catalog_token_is(source, index, "[");
    return opens ? catalog_matching(source, index) + 1 : index + 1;
}

static bool is_known_start(const struct catalog_scan *scan, size_t index)
{
    const struct catalog_layout *layouts = scan->layouts.items;
    for (size_t i = 0; i < scan->layouts.count; i++) {
        if (layouts[i].start == index) {
            return true;
        }
    }
    return false;
}

static bool typedef_before(const struct catalog_source *source, size_t index)
{
    while (index > 0 && !catalog_token_is(source, index - 1, ";") && !catalog_token_is(source, index - 1, "{") &&
           !catalog_token_is(source, index - 1, "}")) {
        index--;
        if (catalog_token_is(source, index, "typedef")) {
            return true;
        }
    }
    return false;
}

static void find_inner(struct catalog_scan *scan)
{
    const struct catalog_source *source = &scan->source;
    scan->inner_walk = true;
    for (size_t index = 0; index < source->count; index++) {
        bool keyword = catalog_token_is(source, index, "struct") || catalog_token_is(source, index, "union");
        if (keyword && !is_known_start(scan, index)) {
            struct_at(scan, index, typedef_before(source, index));
        }
    }
    scan->inner_walk = false;
}

void catalog_layouts_find(struct catalog_scan *scan)
{
    struct walk_state state = {false, false};
    size_t index = 0;
    while (index < scan->source.count) {
        index = top_level_step(scan, index, &state);
    }
    find_inner(scan);
}

const struct catalog_layout *catalog_layout_named(struct catalog_scan *scan, struct text name)
{
    const struct catalog_layout *layouts = scan->layouts.items;
    const struct catalog_layout *found = NULL;
    bool ambiguous = false;
    for (size_t i = 0; i < scan->layouts.count; i++) {
        if (text_equal(layouts[i].name, name)) {
            ambiguous = ambiguous || !layouts[i].file_scope || (found != NULL && found->body != layouts[i].body);
            found = &layouts[i];
        }
    }
    if (found == NULL || ambiguous) {
        catalog_finding(scan, found == NULL ? "layout-not-found" : "layout-ambiguous", text_of(""), name);
        return NULL;
    }
    return found;
}

void catalog_split(struct catalog_scan *scan, struct catalog_span within, const char *separator, struct list *parts)
{
    const struct catalog_source *source = &scan->source;
    size_t start = within.start;
    size_t index = within.start;
    while (index < within.end) {
        bool opens = catalog_token_is(source, index, "{") || catalog_token_is(source, index, "(") || catalog_token_is(source, index, "[");
        if (catalog_token_is(source, index, separator)) {
            struct catalog_span *part = list_add(scan->work.arena, parts, sizeof *part);
            *part = (struct catalog_span){start, index};
            start = index + 1;
        }
        index = opens ? catalog_matching(source, index) + 1 : index + 1;
    }
    if (start < within.end) {
        struct catalog_span *part = list_add(scan->work.arena, parts, sizeof *part);
        *part = (struct catalog_span){start, within.end};
    }
}

bool catalog_is_group(const struct catalog_source *source, struct catalog_span span, const char *open)
{
    return span.end > span.start && catalog_token_is(source, span.start, open) && catalog_matching(source, span.start) == span.end - 1;
}
