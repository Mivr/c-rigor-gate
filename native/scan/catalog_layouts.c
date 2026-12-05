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
    struct catalog_layout shape = {{NULL, 0}, 0, 0, false, catalog_token_is(source, index, "union")};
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
        add_layout(scan, tag, shape);
    }
    return typedef_seen ? add_typedef_names(scan, place, shape) : place;
}

static size_t top_level_step(struct catalog_scan *scan, size_t index, bool *typedef_seen)
{
    const struct catalog_source *source = &scan->source;
    if (catalog_token_is(source, index, "typedef") || catalog_token_is(source, index, ";")) {
        *typedef_seen = catalog_token_is(source, index, "typedef");
        return index + 1;
    }
    if (catalog_token_is(source, index, "struct") || catalog_token_is(source, index, "union")) {
        return struct_at(scan, index, *typedef_seen);
    }
    bool opens = catalog_token_is(source, index, "{") || catalog_token_is(source, index, "(") || catalog_token_is(source, index, "[");
    return opens ? catalog_matching(source, index) + 1 : index + 1;
}

void catalog_layouts_find(struct catalog_scan *scan)
{
    bool typedef_seen = false;
    size_t index = 0;
    while (index < scan->source.count) {
        index = top_level_step(scan, index, &typedef_seen);
    }
}

const struct catalog_layout *catalog_layout_named(struct catalog_scan *scan, struct text name)
{
    const struct catalog_layout *layouts = scan->layouts.items;
    const struct catalog_layout *found = NULL;
    bool ambiguous = false;
    for (size_t i = 0; i < scan->layouts.count; i++) {
        if (text_equal(layouts[i].name, name)) {
            ambiguous = ambiguous || (found != NULL && found->body != layouts[i].body);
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
